#include "archive.h"
#include "results.h"
#include <cmath>

namespace uba::engine {
namespace {
struct Point {
    u64 seq=0,tick=0;
};
Json span(Point a,Point b){
    return {{"first",double(a.seq)},{"last",double(b.seq)},{"start_tick",double(a.tick)},{"end_tick",double(b.tick)}};
}
QJsonValue ratio(double x,double y){return y>0?QJsonValue(x/y):QJsonValue(QJsonValue::Null);}

// Exact nearest ranks. Equal tick distances share a bin and one evidence pair.
class Distribution {
    struct Bin {u64 count=0; Point from,to;};
    QMap<u64,Bin> bins;
    u64 n=0;
    double mean=0,m2=0;
public:
    void add(Point a,Point b){
        if(!a.seq || b.tick<a.tick)return;
        auto dt=b.tick-a.tick;
        auto &v=bins[dt];
        if(!v.count++){v.from=a;v.to=b;}
        const auto delta=dt-mean;
        mean+=delta/++n;
        m2+=delta*(dt-mean);
    }
    QJsonValue json(double hz)const{
        if(!n)return QJsonValue::Null;
        double scale=1e6/hz;
        Json j{{"samples",double(n)},{"mean_us",mean*scale},{"stddev_us",std::sqrt(m2/n)*scale},
               {"min_us",bins.firstKey()*scale},{"max_us",bins.lastKey()*scale},
               {"max_at",span(bins.last().from,bins.last().to)}};
        u64 cumulative=0;
        Json hist;
        for(auto it=bins.cbegin();it!=bins.cend();++it){
            cumulative+=it->count;
            for(int p:{50,90,95,99}){
                const QString key=QString("p%1_us").arg(p);
                if(!j.contains(key) && cumulative*100>=n*p)j[key]=it.key()*scale;
            }
            double us=it.key()*scale;
            auto key=QString::number(us>0?std::exp2(std::ceil(std::log2(us))):0,'g',12);
            hist[key]=hist.value(key).toDouble()+it->count;
        }
        j["histogram_upper_us"]=hist;
        return j;
    }
};
struct Pipe {
    int accepted=-1;
    QByteArray rejected;
    Point retry,event,previous,report,poll,boundary;
    u64 bytes=0;
};
struct Counts {
    Point first,last;
    u64 success=0,bytes=0,attempts=0,naks=0,outNak=0,pingAck=0,pingNak=0,nyets=0,
        stalls=0,retries=0,duplicates=0,unconfirmed=0,polls=0,reports=0,dataAttempts=0;
    Json json(double hz)const{
        if(!first.seq)return {{"available",false}};
        auto j=span(first,last);
        const auto seconds=(last.tick-first.tick)/hz;
        j["available"]=true;
        j["duration_s"]=seconds;
        j["mib_s"]=success?ratio(bytes/1048576.,seconds):QJsonValue(QJsonValue::Null);
        j["retry_ratio"]=ratio(retries,dataAttempts);
#define COUNT(key,value) j[#key]=double(value)
        COUNT(success_packets,success);COUNT(payload_bytes,bytes);COUNT(attempts,attempts);
        COUNT(naks,naks);COUNT(out_nak,outNak);COUNT(ping_ack,pingAck);COUNT(ping_nak,pingNak);
        COUNT(nyets,nyets);COUNT(stalls,stalls);COUNT(retries,retries);COUNT(duplicates,duplicates);
        COUNT(unconfirmed,unconfirmed);COUNT(polls,polls);COUNT(reports,reports);COUNT(data_attempts,dataAttempts);
#undef COUNT
        return j;
    }
};
struct Frame {
    Point start;
    int packets=0,ok=0,bytes=0,polls=0;
    bool broken=false;
};
struct Frames {
    Frame current;
    int frames=0,empty=0,idle=0,idleRun=0,maxIdle=0,emptyRun=0,maxEmpty=0,noPoll=0,bad=0;
    Distribution distances;
    void next(const Packet &p,double hz,Page *out){
        const auto &f=current;
        Point now{p.seq,p.tick};
        if(f.start.seq){
            distances.add(f.start,now);
            double us=(double(p.tick)-f.start.tick)*1e6/hz;
            bool valid=!f.broken && std::abs(us-(p.speed==2?125.:1000.))<=(p.speed==2?2.:10.);
            if(valid){
                ++frames;
                if(!f.packets){++empty;maxEmpty=qMax(maxEmpty,++emptyRun);}else emptyRun=0;
                if(!f.ok){++idle;maxIdle=qMax(maxIdle,++idleRun);}else idleRun=0;
                if(!f.polls)++noPoll;
            }else{++bad;emptyRun=idleRun=0;}
            if(out && out->wanted()){
                auto j=span(f.start,now);
                j["interval_us"]=us;j["valid"]=valid;
                j["bus_packets"]=f.packets;j["success_packets"]=f.ok;
                j["payload_bytes"]=f.bytes;j["polls"]=f.polls;
                out->add(j,{f.start.seq,now.seq,f.start.tick,0,valid});
            }
        }
        current={now};
    }
    Json json(double hz,bool incomplete)const{
        Json j{{"valid_frames",frames},{"invalid_intervals",bad},{"sof_interval",distances.json(hz)}};
        if(frames && !incomplete){
            j["bus_idle"]=empty;j["max_bus_idle_run"]=maxEmpty;
            j["without_success"]=idle;j["max_without_success_run"]=maxIdle;
            j["without_poll"]=noPoll;j["utilization"]=ratio(frames-idle,frames);
        }
        return j;
    }
};
// Merge the wire-order transaction index and the packet stream once. The
// original DATA is needed for retry equality and actual DATA timestamps.
class Monitor {
    const Range range;
    const double hz;
    QString series,from,to;
    u64 request,period,split,expectedHz;
    u64 missedPolls=0;
    Page page;
    QHash<int,Pipe> pipes;
    Distribution spacing,retryWait,timing,requests,reports,polls;
    Frames frames;
    Counts total,burst;
    Point bucket,origin;
    u64 bucketLast=0,bucketNak=0,gapThrough=0;
    bool alignSuccess=false,broken=false,disjoint=false;
    int segment=0;
    u64 bucketBytes=0,bucketPackets=0,ambiguous=0,backwards=0;
    int bursts=0;
    Point previous;
    Json firstRetry,firstAnomaly;
    void emitInterval(QString key,Point a,Point b,Distribution &d){
        if(!a.seq || b.tick<a.tick)return;
        d.add(a,b);
        if(key==series && page.wanted()){
            auto j=span(a,b);j["segment"]=segment;j["us"]=(b.tick-a.tick)*1e6/hz;
            page.add(j,{a.seq,b.seq,a.tick,segment});
        }
    }
    void finishBurst(){
        if(!burst.first.seq)return;
        ++bursts;
        if(series=="bursts" && page.wanted()){
            auto row=burst.json(hz);row["segment"]=segment;
            page.add(row,{burst.first.seq,burst.last.seq,burst.first.tick,segment});
        }
        burst={};
    }
    void finishBucket(bool partial=false){
        if(bucket.seq && series=="periods" && page.wanted()){
            auto j=span(bucket,{bucketLast,bucket.tick+period});
            j["elapsed_ms"]=(bucket.tick-origin.tick)*1000./hz;
            j["break_before"]=disjoint;
            j["partial"]=partial;
            j["valid"]=!broken;
            // Fixed-width bins, including the tail. A partial bin is a lower bound.
            j["payload_bytes"]=double(bucketBytes);
            j["success_packets"]=double(bucketPackets);
            j["out_nak"]=double(bucketNak);
            j["mib_s"]=ratio(bucketBytes*hz/1048576.,period);
            page.add(j,{bucket.seq,bucketLast,bucket.tick,0,!broken,disjoint,partial});
        }
        bucketBytes=bucketPackets=bucketNak=0;
        broken=disjoint=false;
    }
    void sample(Point start,Point end,const Transaction &t,bool success){
        if(series!="periods")return;
        if(!origin.seq){
            if(alignSuccess && !success)return;
            origin=bucket=start;
        }
        if(start.tick<bucket.tick){broken=true;return;}
        const auto steps=(start.tick-bucket.tick)/period;
        if(steps){
            const bool skip=steps>1 || broken || gapThrough;
            finishBucket();
            bucket={start.seq,bucket.tick+steps*period};
            disjoint=skip;
        }
        if(gapThrough){
            if(gapThrough>=bucket.tick)broken=true;
            gapThrough=0;
        }
        bucketLast=end.seq;
        bucketNak+=t.token==Out && t.reply==Nak;
        if(success){++bucketPackets;bucketBytes+=t.bytes;}
    }
public:
    explicit Monitor(Json a,double clock):range(a),hz(clock),series(a.value("series").toString("bursts")),
        from(a.value("from").toString("SUCCESS")),to(a.value("to").toString("SUCCESS")),
        request(number(a,"request_bytes")),period(u64(number(a,"period_us",100000)*hz/1e6)),
        split(u64(number(a,"burst_gap_us",10000)*hz/1e6)),
        expectedHz(number(a,"expected_hz")),page(a){
        alignSuccess=a.value("align")=="first_success";
        require(!a.contains("align") || series=="periods","align 仅适用于 periods");
        require(period && split,"统计周期及分组间隔必须大于零");
        require(!request || (range.address>=0 && range.endpoint>0 && !range.direction.isEmpty()),
                "推算请求边界需要指定单个地址、端点和方向");
    }
    void gap(Point at,u64 through=0){
        frames.current.broken=true;pipes.clear();finishBurst();++segment;
        if(!bucket.seq || !range.contains(at.seq,at.tick))return;
        // A boundary can occur long after the last target transaction, or
        // cover several periods. Only invalidate buckets it actually overlaps.
        if(at.tick<bucket.tick+period)broken=true;
        gapThrough=qMax(gapThrough,qMax(at.tick,through));
    }
    void reset(const control::Record &r){
        if(r.status!="OK")return;
        const auto &q=r.fields;
        if(q.type==2 && q.request==1 && !q.value && q.index<256)
            pipes.remove(r.address*256+q.index);
        if((q.type==0 && (q.request==5 || q.request==9)) || (q.type==1 && q.request==11)){
            for(auto i=pipes.begin();i!=pipes.end();){
                if(i.key()/256==r.address)i=pipes.erase(i);
                else ++i;
            }
        }
    }
    void packet(const Packet &p){
        if(!range.contains(p.seq,p.tick))return;
        if(previous.seq && p.tick<previous.tick){++backwards;gap({p.seq,p.tick});}
        previous={p.seq,p.tick};
        if(p.pid==Sof && !p.bad())frames.next(p,hz,series=="frames"?&page:nullptr);
        else ++frames.current.packets;
        if(p.bad())frames.current.broken=true;
    }
    void visit(const Transaction &t,const Packet &data){
        if(t.flags&Transaction::Barrier)pipes.clear();
        if(t.token==Setup){pipes.remove(t.addr*256);pipes.remove(t.addr*256+128);}
        if(!range.accepts(t.addr,t.endpoint,t.token))return;
        Point start{t.first,t.tick},end{t.last,t.tick+t.span};

        auto &pipe=pipes[t.addr*256+(t.endpoint&15)+(t.token==In?128:0)];
        const bool clean=!(t.flags&(Transaction::Broken|Transaction::Sliced|Transaction::Inferred));
        const bool hasData=t.data!=Invalid && data.tokenSeq==t.first;
        bool confirmed=clean && hasData && (t.reply==Ack || (t.token==Out && t.reply==Nyet));
        const bool toggle=t.data==Data0 || t.data==Data1;
        const bool duplicate=confirmed && toggle && t.data==pipe.accepted;
        // The previous acknowledged PID is relevant even just before the
        // requested range. Counts and latency samples stay inside the range.
        if(confirmed && toggle)pipe.accepted=t.token==Setup?-1:t.data;
        if(!range.contains(start.seq,start.tick) || !range.contains(end.seq,end.tick)){
            if(!clean || t.reply==Stall)pipe={};
            return;
        }
        if(burst.first.seq && start.tick>burst.last.tick+split)finishBurst();
        bool success=confirmed && toggle && !duplicate && t.token!=Setup;
        const bool retry=clean && hasData && pipe.retry.seq && pipe.rejected==data.raw;
        if(retry){
            emitInterval("retries",pipe.retry,start,retryWait);
            if(firstRetry.isEmpty())firstRetry=span(pipe.retry,start);
        }
        if(hasData || t.reply==Stall || !clean){
            pipe.retry={};pipe.rejected.clear();
            if(clean && hasData && (t.reply==Nak || t.reply==Invalid) && !(t.flags&Transaction::Iso)){
                pipe.retry=end;pipe.rejected=data.raw;
            }
        }
        if(duplicate || !clean || t.reply==Stall){
            if(firstAnomaly.isEmpty())firstAnomaly=span(start,end);
        }
        if(!clean || t.reply==Stall)pipe={};
        for(auto c:{&total,&burst}){
            if(!c->first.seq)c->first=start;
            c->last=end;++c->attempts;
            c->dataAttempts+=hasData;c->duplicates+=duplicate;c->retries+=retry;
            c->unconfirmed+=!clean || (hasData && t.reply==Invalid) || (confirmed && !toggle);
            c->outNak+=t.token==Out && t.reply==Nak;c->naks+=t.reply==Nak;
            c->pingAck+=t.token==Ping && t.reply==Ack;c->pingNak+=t.token==Ping && t.reply==Nak;
            c->stalls+=t.reply==Stall;c->nyets+=t.reply==Nyet;
            c->polls+=t.token==In;c->reports+=success && t.token==In && t.bytes;
            if(success){++c->success;c->bytes+=t.bytes;}
        }
        sample(start,end,t,success);
        if(!clean)return;
        auto event=[&](QString key,Point point){
            if(key==to && pipe.event.seq){
                emitInterval("timing",pipe.event,point,timing);
                pipe.event={};
            }
            if(key==from)pipe.event=point;
        };
        event(pidName(t.token),start);
        if(success)event("SUCCESS",start);
        if(success && t.token==In && t.bytes)event("REPORT",start);
        if(t.token==In){
            ++frames.current.polls;
            if(expectedHz && pipe.poll.seq){
                auto slotsElapsed=qRound64((start.tick-pipe.poll.tick)*double(expectedHz)/hz);
                if(slotsElapsed>1)missedPolls+=u64(slotsElapsed-1);
            }
            emitInterval("polls",pipe.poll,start,polls);
            pipe.poll=start;
        }
        if(hasData)event("DATA",{data.seq,data.tick});
        if(t.reply!=Invalid){
            event("HANDSHAKE",end);
            event(pidName(t.token)+"_"+pidName(t.reply),end);
        }
        if(!success)return;
        ++frames.current.ok;frames.current.bytes+=t.bytes;
        emitInterval("success",pipe.previous,start,spacing);
        pipe.previous=start;
        if(t.token==In && t.bytes){
            emitInterval("reports",pipe.report,start,reports);
            pipe.report=start;
        }
        if(request){
            emitInterval("requests",pipe.boundary,start,requests);
            pipe.boundary={};
            pipe.bytes+=t.bytes;
            if(pipe.bytes>=request){
                pipe.bytes%=request;
                if(!pipe.bytes)pipe.boundary=end;
                else ++ambiguous;
            }
        }
    }
    Json finish(const Archive &h,Json args){
        finishBurst();
        finishBucket(bucket.seq && total.last.tick<bucket.tick+period);
        auto j=total.json(hz);
        auto warnings=h.info["warnings"].toArray();
        if(!total.first.seq)warnings.append("范围内未观察到目标事务");
        if(total.unconfirmed)warnings.append("含未确认、推断或截短事务，已从有效载荷排除");
        if(total.duplicates)warnings.append("相同 DATA PID 再次获确认，已按疑似重复排除");
        if(backwards || frames.bad)warnings.append("时间回退或 SOF 间隔异常，相关帧和速率可能不完整");
        if(ambiguous)warnings.append("推定边界落在包内，未计算该处等待时间");
        j["archive_id"]=h.id;j["parameters"]=args;j["tick_hz"]=hz;
        j["analysis_version"]=analysisVersion();
        j["warnings"]=warnings;j["complete"]=warnings.isEmpty();
        j["first_retry"]=firstRetry;j["first_anomaly"]=firstAnomaly;
        j["sof"]=frames.json(hz,!h.info["complete"].toBool());
        j["burst_count"]=bursts;
        j["interval"]=timing.json(hz);j["success_interval"]=spacing.json(hz);
        j["retry_wait"]=retryWait.json(hz);
        if(request){
            j["request_boundary"]="inferred_from_payload";j["request_wait"]=requests.json(hz);
        }
        if(total.polls){
            auto p=polls.json(hz),r=reports.json(hz);
            j["poll_interval"]=p;j["report_interval"]=r;
            if(expectedHz && !p.isNull() && warnings.isEmpty())
                j["estimated_missing_polls"]=double(missedPolls);
            j["window_report_hz"]=total.reports?ratio(total.reports*hz,total.last.tick-total.first.tick):QJsonValue(QJsonValue::Null);
            j["poll_hz"]=ratio(1e6,p.toObject()["mean_us"].toDouble());
            j["report_hz"]=ratio(1e6,r.toObject()["mean_us"].toDouble());
        }
        if(origin.seq)j["origin_tick"]=double(origin.tick);
        j["series"]=page.json();
        if(!total.first.seq)return results::measured(j,{});
        return results::measured(j,{total.first.seq,total.last.seq,total.first.tick});
    }
};
}
Json analyze(const Archive &h,Json args,Progress &progress){
    h.verify();
    auto report=h.run.traffic->latest();
    require(report && h.stats.hz,"协议索引或时钟不可用");
    Monitor monitor(args,h.stats.hz);
    auto &tx=report->transactions;
    QVector<Transaction> block;
    // Completion order of control records need not equal SETUP order.
    QMap<u64,control::Record> resets;
    for(int i=0;i<report->controlIndex.blocks();++i){
        progress.check();
        for(const auto &r:report->controlIndex.block(i))
            if(r.status=="OK" && r.fields.type<=2 && (r.fields.request==1 || r.fields.request==5 ||
               r.fields.request==9 || r.fields.request==11))resets.insert(r.last,r);
    }
    int b=0,pos=0;
    Packet data;
    auto &s=*h.session;
    for(int i=0;i<s.pages();++i){
        progress.check();
        QVector<Boundary> markers;
        auto packets=s.readPage(i,&markers);
        int marker=0;
        // The position after the last packet can contain MARKs and real gaps.
        for(int k=0;k<=packets.size();++k){
            while(marker<markers.size() && markers.at(marker).before==k){
                const auto &m=markers.at(marker++);
                if(!m.isMetadata())monitor.gap({m.seq,m.tick},m.spanEnd);
            }
            if(k==packets.size())break;
            if(!(k%2048)){
                progress.check();
                progress.percent=int(100.*(i+k/double(packets.size()))/s.pages());
            }
            const auto &p=packets.at(k);
            monitor.packet(p);
            if(!resets.isEmpty() && resets.firstKey()==p.seq){
                monitor.reset(resets.first());resets.erase(resets.begin());
            }
            if(p.data())data=p;
            if(pos==block.size() && b<tx.blocks()){block=tx.block(b++);pos=0;}
            if(pos<block.size() && block.at(pos).last==p.seq)monitor.visit(block.at(pos++),data);
        }
    }
    return monitor.finish(h,args);
}
}
