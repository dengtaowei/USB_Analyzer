#include "archive.h"
#include "results.h"
#include "../fileerror.h"
#include "../filter.h"
#include "../preview.h"
#include "../protocolquery.h"
#include "../iso/profile.h"
#include "../iso/wav.h"
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QSaveFile>
#include <QThread>

namespace uba::engine {
CapturePolicy policy(Json o){
    QString mode=o.value("mode").toString("RAW"),speed=o.value("speed").toString("HS");
    require(speed=="FS" || speed=="HS","速度应为 FS 或 HS");
    require(mode=="FILTER" || mode=="RAW","模式应为 RAW 或 FILTER");
    require(!o.contains("policy") || o["policy"].isObject(),"policy 应为对象");
    Json spec=o.value("policy").toObject();
    require(mode=="FILTER" || spec.isEmpty(),"RAW 不支持硬件过滤策略");
    require(compact(spec).toUtf8().size()<=65536,"策略超过 64 KiB");
    CapturePolicy p=mode=="FILTER"?CapturePolicy::fromJson(compact(spec)):CapturePolicy();
    p.setFullSpeed(speed=="FS");
    const auto ms=number(o,"duration_ms",1000);
    require(ms>=100 && ms<=u64(p.maxMs()),"采集时长超出范围");
    return p;
}
static Json counters(const Stats &s,QStringList warnings){
    Json pids;
    for(int i=0;i<PidCount;i++)if(s.counts[i])pids[pidName(i)]=double(s.counts[i]);
    if(s.gaps || s.lost || s.blindTicks || s.skipped || s.clipped)
        warnings<<"采集有缺口或裁剪，跨缺口的重试、间隔与吞吐不完整";
    if(s.filtered || s.summarizedNak || s.statsPackets || s.foldedSof || s.lpmGroups)
        warnings<<"存在过滤或汇总，逐包统计仅覆盖可见记录，不能直接判断总线空闲";
    if(s.sliced)warnings<<"存在载荷截短，无法核实内容，性能分析排除截短 DATA";
    if(s.errors)warnings<<"存在错误包，性能分析排除损坏事务";
    Json j{{"pids",pids},{"speed",s.speedMask==2?"FS":s.speedMask==4?"HS":"unknown"},
           {"warnings",Array::fromStringList(warnings)},{"complete",warnings.isEmpty()},
           {"tick_hz",double(s.hz)},{"trigger_seq",double(s.triggerSeq)},{"trigger_rule",s.triggerRule},
           {"trigger_tick",double(s.triggerTick)},{"last_tick",double(s.lastTick)},{"clipped",s.clipped}};
#define COUNT(k) j[#k]=double(s.k)
    COUNT(bytes);COUNT(packets);COUNT(lost);COUNT(gaps);COUNT(skipped);COUNT(errors);COUNT(filtered);
    COUNT(sliced);COUNT(packedNak);COUNT(summarizedNak);COUNT(statsPackets);COUNT(foldedSof);COUNT(blindTicks);
#undef COUNT
    return j;
}
static void expand(QString src,QString dst,Progress &progress){
    QProcess zstd;
    zstd.start("zstd",{"-dc","--",src});
    require(zstd.waitForStarted(),"读取 .zst 需要 PATH 中的 zstd");
    QSaveFile f(dst);
    if(!f.open(QIODevice::WriteOnly))throw fileFailure(f,"无法创建解压缓存");
    do{
        if(progress.cancel){zstd.kill();zstd.waitForFinished();progress.check();}
        zstd.waitForReadyRead(50);
        auto data=zstd.readAllStandardOutput();
        if(f.write(data)!=data.size())throw fileFailure(f,"解压缓存写入失败");
    }while(zstd.state()!=QProcess::NotRunning);
    require(zstd.exitStatus()==QProcess::NormalExit && zstd.exitCode()==0,
            "zstd 解压失败 "+QString::fromLocal8Bit(zstd.readAllStandardError()));
    if(!f.commit())throw fileFailure(f,"解压缓存保存失败");
}
Handle restore(Json info,Progress &progress){
    QString path=required(info,"local_path");
    auto h=load(required(info,"archive_id"),Job{path},info,{},progress);
    require(h->info["size"]==info["size"] && h->info["modified"]==info["modified"],
            "归档已变化，请用 archive_open 创建新记录");
    return h;
}
void Archive::verify()const{verifyArchive(info);}
void verifyArchive(Json info){
    QFileInfo f(required(info,"local_path"));
    require(f.isFile() && f.size()==qint64(info["size"].toDouble()) &&
            f.lastModified().toMSecsSinceEpoch()==qint64(info["modified"].toDouble()),
            "归档已移动或变化，请重新打开");
}
Handle load(QString id,Job job,Json options,StreamFactory open,Progress &progress){
    auto h=std::make_shared<Archive>();
    h->id=id;
    auto src=options.value("path").toString(job.path);
    require(QDir::isAbsolutePath(src),"需要绝对路径");
    if(!job.ms && src!=job.path && !QFile::exists(job.path))expand(src,job.path,progress);
    const QFileInfo source(job.path);
    const qint64 initialTime=job.ms?0:source.lastModified().toMSecsSinceEpoch();
    const qint64 initialSize=job.ms?0:source.size();
    auto formats=options.contains("streams")?iso::parseProfile(options["streams"].toArray()):QVector<iso::Format>{};
    progress.check();
    h->run=desktopServices().createAnalysis(formats);
    job.digest=!job.ms;
    h->session=std::make_shared<Session>(job,std::move(h->run.sinks),std::move(open));
    Update u;
    Array trace;
    u64 lastMs=0,errors=0,trigger=0;
    u64 lastBytes=0;
    QElapsedTimer elapsed;elapsed.start();
    for(;;){
        if(progress.cancel)h->session->stop=true;
        if(h->session->take(u)){
            progress.percent=u.percent;
            Json status=counters(u.stats,u.analysisWarnings);
            status["elapsed_ms"]=double(elapsed.elapsed());
            status["receiving"]=bool(h->session->receiving);
            if(job.ms){
                const auto ms=u.traffic.ms,bytes=u.traffic.total-lastBytes;
                lastBytes=u.traffic.total;
                trace.append(Json{{"ms",double(ms)},{"mib_s",bytes*1000./1048576/qMax<u64>(1,ms-lastMs)},
                    {"fault",errors!=u.stats.errors+u.stats.lost+u.stats.gaps},
                    {"trigger",trigger!=u.stats.triggerSeq}});
                if(trace.size()>120)trace.removeFirst();
                errors=u.stats.errors+u.stats.lost+u.stats.gaps;
                trigger=u.stats.triggerSeq;lastMs=ms;
                Json endpoints;
                for(auto it=u.traffic.bytes.cbegin();it!=u.traffic.bytes.cend();++it){
                    const auto [addr,ep,token]=it.key();
                    endpoints[QString("%1/%2 %3").arg(addr).arg(ep).arg(pidName(token))]=double(it.value());
                }
                status["observed_bytes"]=double(u.traffic.total);
                status["firmware_cap2"]=QString::number(u.traffic.firmwareCaps);
                status["trace"]=trace;status["observed"]=endpoints;
            }
            progress.publish(status);
            if(u.finished)break;
        }
        QThread::msleep(12);
    }
    require(u.error.isEmpty(),u.error);
    require(u.stats.last,"归档读取已取消或不完整");
    h->stats=u.stats;
    QFileInfo f(job.path);
    require(job.ms || (f.size()==initialSize && f.lastModified().toMSecsSinceEpoch()==initialTime),
            "读取期间归档发生变化");
    h->info=progress.snapshot();
    h->info["analysis_version"]=analysisVersion();
    h->info["uba_version"]=u.stats.version;
    h->info["run_id"]=QString::number(u.stats.run);
    if(!u.sha256.isEmpty()){
        require(!options.contains("sha256") || options.value("sha256")==u.sha256,
                "归档内容已变化，请重新打开");
        h->info["sha256"]=u.sha256;
    }
    h->info["size"]=double(f.size());
    h->info["modified"]=double(f.lastModified().toMSecsSinceEpoch());
    h->info["archive_id"]=id;
    h->info["path"]=src;
    h->info["local_path"]=job.path;
    h->info["stopped"]=u.stopped;
    h->info["pages"]=h->session->pages();
    if(options.contains("streams"))h->info["streams"]=options["streams"];
    return h;
}
static Json packet(const Packet &p){
    return {{"seq",double(p.seq)},{"tick",double(p.tick)},{"pid",pidName(p.pid)},
        {"token_seq",double(p.tokenSeq)},{"address",p.addr},{"endpoint",p.ep},
        {"summary",p.summary()},{"status",p.status()},{"inferred",p.inferred},
        {"wire_bytes",p.wireSize()},{"hex",QString::fromLatin1(p.raw.toHex(' '))},
        {"suffix_hex",QString::fromLatin1(p.suffix.toHex(' '))},{"trigger",p.triggerRule}};
}
static Json packets(const Archive &h,QString op,Json a,Progress &progress,const PacketWriter &writer={}){
    Range r(a);
    if(op=="packet_get" || op=="packet_context"){
        u64 seq=number(a,"seq"),radius=op=="packet_get"?0:number(a,"radius",5);
        require(seq && radius<=127,"需要有效包号和 0–127 的上下文半径");
        r.first=seq>radius?seq-radius:1;r.last=seq+radius;
        a["limit"]=int(radius*2+1);
    }
    Page out(a);
    Filter filter;
    filter.hideSof=false;
    filter.parse(a.value("filter").toString());
    auto search=a.value("text").toString();
    auto &s=*h.session;
    auto end=qMin(s.pages(),s.pageFor(r.last)+1);
    for(int i=s.pageFor(r.first);i<end;++i){
        progress.check();
        progress.percent=int(100.*i/end);
        auto page=s.readPage(i);
        for(int k=0;k<page.size();++k){
            const auto &p=page.at(k);
            if(!r.contains(p.seq,p.tick) || !r.accepts(p.addr,p.ep,p.tokenPid()?p.pid:p.token) ||
                !filter.accepts(page,k,s.trailingNak(i)))continue;
            if(!search.isEmpty() && !p.summary().contains(search,Qt::CaseInsensitive) &&
               !QString::fromLatin1(p.raw.toHex(' ')).contains(search,Qt::CaseInsensitive))continue;
            if(writer)writer(p);
            if(out.wanted())out.add(packet(p),{p.seq,p.seq,p.tick});
        }
    }
    if(op=="packet_get")require(out.count==1,"包号不存在或已被过滤");
    return out.json();
}
Packet PacketLookup::get(Session &session,u64 seq){
    int page=session.pageFor(seq);
    if(page!=index){
        rows=session.readPage(page);
        index=page;
    }
    auto i=std::lower_bound(rows.cbegin(),rows.cend(),seq,[](const Packet &p,u64 n){return p.seq<n;});
    require(i!=rows.cend() && i->seq==seq,"证据包不存在 #"+QString::number(seq));
    return *i;
}
Json Archive::query(QString op,Json a,Progress &progress)const{
    verify();
    if(op=="session_add_evidence"){
        PacketLookup lookup;
        auto point=[&](u64 seq){return lookup.get(*session,seq);};
        auto p=point(number(a,"seq"));
        const auto last=a.contains("last")?point(number(a,"last")).tick:p.tick;
        const auto start=number(a,"start_tick"),end=number(a,"end_tick",UINT64_MAX);
        require(start<=p.tick && p.tick<=end && start<=last && last<=end,
                QString("证据时间窗必须包含首尾包，实际 tick 为 %1 和 %2").arg(p.tick).arg(last));
        if(a.contains("last"))a["last_tick"]=double(last);
        a["tick"]=double(p.tick);a["address"]=p.addr;a["endpoint"]=p.ep;
        return a;
    }
    if(op.startsWith("packet_"))return packets(*this,op,a,progress);
    if(op=="policy_preview")return previewPolicy(*session,stats,policy(a),&progress.cancel);
    Page page(a);
    auto streams=run.streams->latest();
    if(op=="archive_export"){
        auto path=required(a,"path");
        require(QDir::isAbsolutePath(path) && !QFile::exists(path),"导出需要不存在的绝对路径");
        if(path.endsWith(".wav",Qt::CaseInsensitive)){
            int i=a.value("stream").toInt(1)-1;
            require(streams && i>=0 && i<streams->streams.size(),"无效音频流");
            auto &s=streams->streams.at(i);
            return iso::exportWav(s,streams->hz,path,
                iso::FrameRange::parse(a.value("frames").toString("all"),s.audio.pcm.frames),
                a.value("gain_db").toDouble(),a.value("fill_silence").toBool(),&progress.cancel);
        }
        require(path.endsWith(".pcapng",Qt::CaseInsensitive),"导出支持 .pcapng 或 .wav");
        Json result;
        QTemporaryDir temporary(QFileInfo(path).absolutePath()+"/.usb-export-XXXXXX");
        require(temporary.isValid(),"无法创建导出临时目录");
        auto target=temporary.filePath("data.pcapng");
        exportPcap(target,stats.hz,[&](const PacketWriter &write){
            result=packets(*this,op,a,progress,write);
            progress.check();
        });
        progress.check();
        require(QFile::rename(target,path),"无法生成 PCAPNG，请检查目标是否已存在");
        return {{"packets",result["total"]},{"path",path}};
    }
    if(op=="iso_analyze" || op=="audio_analyze"){
        require(bool(streams),"没有可用的等时分析");
        auto j=streams->json();
        auto rows=j.take("streams").toArray();
        const auto key=a.value("series").toString();
        if(!key.isEmpty()){
            int i=a.value("stream").toInt(1)-1;
            require(i>=0 && i<rows.size() && (key=="events" || key=="points"),"无效流编号或序列");
            const auto &stream=streams->streams.at(i);
            const auto entries=rows.at(i).toObject().value(key).toArray();
            for(int k=0;k<entries.size();++k)if(page.wanted()){
                if(key=="events"){
                    const auto &e=stream.events.at(k);
                    page.add(entries.at(k).toObject(),{e.seq,e.endSeq,e.tick});
                }else{
                    const auto &p=stream.points.at(k);
                    page.add(entries.at(k).toObject(),{p.seq,p.seq,p.tick,-1,p.valid});
                }
            }
        }else for(int i=0;i<rows.size();++i)if(page.wanted()){
            auto r=rows.at(i).toObject();
            r.remove("events");r.remove("points");
            const auto &stream=streams->streams.at(i);
            page.add(r,{stream.first,stream.last});
        }
        auto timeline=j["timeline"].toObject();
        timeline.remove("sof_breaks");
        auto result=page.json();result["timeline"]=timeline;
        return result;
    }
    auto report=run.traffic->latest();
    require(bool(report),"没有可用的协议索引");
    auto &t=*report;
    Range r(a);
    if(op=="transaction_query"){
        auto &index=t.transactions;
        for(int i=index.firstBlock(r.first);i<index.blocks() && index.overlaps(i,r.first,r.last);++i){
            progress.check();
            for(auto &x:index.block(i)){
                if(!r.contains(x.first,x.tick) || !r.accepts(x.addr,x.endpoint,x.token) || !page.wanted())continue;
                Json row=x.row(stats.hz).json(stats.hz);
                row["token"]=pidName(x.token);row["flags"]=x.flags;
                if(x.data!=Invalid)row["data_pid"]=pidName(x.data);
                if(x.reply!=Invalid)row["reply"]=pidName(x.reply);
                page.add(row,{x.first,x.last,x.tick});
            }
        }
    }else if(op=="control_transfer"){
        if(a.contains("seq")){
            const auto detail=control::detail(t,number(a,"seq"));
            return results::measured(detail.json(),{detail.row.first,detail.row.last,detail.row.tick});
        }
        auto p=control::Pattern::parse(a.value("pattern").toString("????????????????"));
        p.address=r.address;
        for(int i=0;i<t.controlIndex.blocks();++i){
            progress.check();
            for(auto &x:t.controlIndex.block(i))
                if(r.contains(x.seq,x.tick) && p.matches(x.fields,x.address) && page.wanted()){
                    auto row=x.json(stats.hz);
                    row["seq"]=double(x.seq);
                    page.add(row,{x.first,x.last,x.tick});
                }
        }
    }else if(op=="descriptor_decode"){
        for(int i=0;i<t.history.blocks();++i)
            for(auto &d:t.history.block(i))if(page.wanted())page.add(d.tree().json());
        for(auto &d:t.devices)if(page.wanted())page.add(d.tree().json());
    }else if(op=="endpoint_statistics"){
        for(auto &e:t.endpoints)if(page.wanted())page.add(e.json(stats.hz),{e.first,e.last,e.tick});
    }else if(op=="protocol_query" || op=="anomaly_query"){
        auto visit=[&](const Observation &e){
            if(e.last<r.first || e.first>r.last)return;
            if((op!="anomaly_query" || e.abnormal()) && page.wanted())page.add(e.json(stats.hz),{e.first,e.last,e.tick});
        };
        auto text=a.value("query").toString().trimmed();
        if(text.isEmpty()){
            for(int i=0;i<t.events.blocks();++i){
                progress.check();
                if(t.events.overlaps(i,r.first,r.last))for(auto &e:t.events.block(i))visit(e);
            }
        }else uba::query(t,streams.get(),session.get(),{text,false},visit,[&]{return bool(progress.cancel);});
    }else throw Failure{"未知分析命令 "+op};
    return page.json();
}
}
