#include "protocolquery.h"
#include "filter.h"
#include "session.h"
#include <QRegularExpression>
#include <cmath>

namespace uba {
QString durationText(u64 ticks,u64 hz){
    if(!hz)return "—";
    double us=double(ticks)*1e6/hz;
    if(us>=1e6)return QString::number(us/1e6,'f',4)+" s";
    if(us>=1000)return QString::number(us/1000,'f',3)+" ms";
    return QString::number(us,'f',3)+" µs";
}
QStringList queryExamples(){
    return {"pid == NAK","ep == 1 && direction == IN","packet.error","data=80:06",
        "transaction.duration > 100us","transaction.reply == STALL","transaction.token == IN",
        "transfer.duration > 10ms","transfer.nak_count > 100","poll.count >= 1","poll.duration >= 1ms","transfer.bytes >= 512",
        "control.request == GET_DESCRIPTOR","control.status == STALL","scsi.opcode == WRITE10","scsi.status == FAILED",
        "scsi.status == FAILED && transaction.reply == NAK",
        "uvc.frame.error == true","uvc.frame.status == FRAME_LONG","uac.sample_rate == 48000"};
}
Observation periodRow(const iso::Period &v){
    bool audio=v.code.startsWith("AUDIO");
    QString label=v.code+" · "+QString::number(v.amount,'f',audio?2:0)+(audio?" Hz":" B");
    return {v.first,v.last,audio?0:u64(v.amount),v.address,v.endpoint,audio?EventKind::Audio:EventKind::Video,label,
            0,v.tick,v.span,0,v.code};
}
QVector<u64> busEdges(const TrafficReport &r,Cancel cancelled,u64 left,u64 right){
    QVector<u64> edges;
    for(int b=0;b<r.bus.blocks() && !cancelled();++b){
        if(!r.bus.inTime(b,left,right))continue;
        for(const auto &row:r.bus.block(b)){
            if(row.kind!=EventKind::Bus)continue;
            for(u64 t:{row.tick,row.tick+row.span})
                if(left<=t && t<=right)edges.append(t);
        }
    }
    if(!cancelled())std::sort(edges.begin(),edges.end());
    return edges;
}
void NakRuns::flush(){
    if(!pending.naks)return;
    if(pending.naks>1){
        pending.kind=EventKind::NakRun;
        pending.code="NAK_RUN";
        pending.summary=pidName(token)+QString(" → NAK × %1").arg(pending.naks);
    }
    consume(pending);
    pending={};
}
void NakRuns::push(const Transaction &t,u64 hz){
    if(t.reply!=Nak || (t.flags&Transaction::Broken)){
        flush();consume(t.row(hz));return;
    }
    if((t.flags&Transaction::Barrier) || t.token!=token || t.owner!=pending.owner ||
        t.addr!=pending.address || t.endpoint!=pending.endpoint)flush();
    if(pending.naks && !edges.isEmpty()){
        const auto edge=std::upper_bound(edges.cbegin(),edges.cend(),pending.tick);
        if(edge!=edges.cend() && *edge<=t.tick)flush();
    }
    if(!pending.naks){pending=t.row(hz);token=t.token;return;}
    ++pending.naks;pending.last=t.last;pending.span=t.tick+t.span-pending.tick;
    pending.bytes+=t.bytes;
}
namespace {
struct Term {
    QString field,op,value;
    double number=0;
    bool compare(double v)const{
        if(op=="<")return v<number;
        if(op==">")return v>number;
        if(op=="<=")return v<=number;
        if(op==">=")return v>=number;
        return (v==number)!=(op=="!=");
    }
    bool match(const QString &s)const{
        return !s.isEmpty() && (s==value)!=(op=="!=");
    }
};
struct Plan {
    QVector<Term> common,tx,transfer,media;
    Filter raw;
    bool packets=false;
    explicit Plan(const QueryOptions &opt){
        QString text=opt.text.simplified().toUpper();
        require(text.size()<=512,"查询过长");
        require(!text.startsWith("&&") && !text.endsWith("&&") && !text.contains("||") &&
                !text.contains(QRegularExpression("&&\\s*&&")),"多个条件请用 && 连接");
        text.replace(QRegularExpression("\\s*(==|!=|>=|<=|=|>|<)\\s*"),"\\1");
        const QRegularExpression typed("\\b(TRANSACTION|TRANSFER|POLL|SCSI|CONTROL|UVC|UAC)\\.");
        if(!typed.match(text).hasMatch() && !opt.fold && !opt.owner && !opt.first){
            require(!text.isEmpty(),"请输入查询条件");
            packets=true;raw.hideSof=false;
            raw.parse(text.replace(QRegularExpression("\\bPACKET\\."),""));
            return;
        }
        const QRegularExpression expr("^([A-Z_.]+)(==|!=|>=|<=|=|>|<)([^=<>!]+)$");
        const QRegularExpression numeric("^([0-9]+(?:\\.[0-9]+)?)(US|MS|S|ΜS)?$");
        for(const auto &part:text.replace("&&"," ").split(' ',Qt::SkipEmptyParts)){
            auto m=expr.match(part);
            require(m.hasMatch(),"无效条件 "+part);
            Term term{m.captured(1),m.captured(2),m.captured(3)};
            auto f=term.field;
            bool time=f=="POLL.DURATION" || f=="TRANSFER.DURATION" || f=="TRANSACTION.DURATION";
            if(time || f=="POLL.COUNT" || f=="ADDR" || f=="EP" || f=="TRANSFER.NAK_COUNT" || f=="TRANSFER.BYTES" ||
               f=="TRANSACTION.BYTES" || f=="UAC.SAMPLE_RATE"){
                auto n=numeric.match(term.value);
                require(n.hasMatch(),"数值无效 "+part);
                auto unit=n.captured(2);
                require(time?!unit.isEmpty():unit.isEmpty(),"耗时请带 us、ms 或 s，其他数值不带单位");
                term.number=n.captured(1).toDouble()*(unit=="MS"?1e3:unit=="S"?1e6:1);
                require(std::isfinite(term.number),"数值超出范围");
                if(f=="ADDR" || f=="EP")require(term.number<=(f=="ADDR"?127:15) &&
                       term.number==std::floor(term.number),"地址或端点超出范围");
            }else{
                require(term.op=="=" || term.op=="==" || term.op=="!=","此字段只支持 == 或 !=");
                if(f=="DIRECTION")require(term.value=="IN" || term.value=="OUT","方向应为 IN 或 OUT");
                else if(f=="UVC.FRAME.ERROR")require(term.value=="TRUE" || term.value=="FALSE","请输入 true 或 false");
                else if(f=="PID" || f=="TRANSACTION.PID" || f=="TRANSACTION.TOKEN" || f=="TRANSACTION.REPLY"){
                    int i=0;while(i<Invalid && pidName(i)!=term.value)++i;
                    require(i<Invalid,"无效 PID "+term.value);term.number=i;
                }else if(f=="CONTROL.STATUS")require(QStringList{"OK","STALL","INTERRUPTED","GAP","INCOMPLETE"}.contains(term.value),
                    "无效控制传输状态 "+term.value);
                else require(f=="CONTROL.REQUEST" || f=="SCSI.OPCODE" || f=="SCSI.STATUS" ||
                            f=="UVC.FRAME.STATUS","未知字段或不支持的组合 "+f);
            }
            if(f.startsWith("TRANSACTION.") || f=="PID")tx<<term;
            else if(f.startsWith("UVC.") || f.startsWith("UAC."))media<<term;
            else if(f.contains('.'))transfer<<term;
            else common<<term;
        }
        bool poll=false;
        for(const auto &c:transfer)poll|=c.field.startsWith("POLL.");
        if(poll){
            require(tx.isEmpty() && !opt.fold,"汇总轮询无法关联到单次事务");
            for(const auto &c:transfer)require(c.field.startsWith("POLL."),"轮询汇总可附加地址、端点和方向");
        }
        require(media.isEmpty() || (tx.isEmpty() && transfer.isEmpty() && !opt.fold),"音视频查询可附加地址、端点、方向");
        require(!opt.fold || !tx.isEmpty() || transfer.isEmpty(),"折叠仅用于事务查询");
    }
    bool address(int addr,int ep,int token=-1)const{
        for(const auto &c:common){
            if(c.field=="ADDR" && (addr<0 || !c.compare(addr)))return false;
            if(c.field=="EP" && (ep<0 || !c.compare(ep&15)))return false;
            if(c.field=="DIRECTION"){
                if(ep<0 || (!ep && token<0))return false;
                if(!c.match((token==In || (ep&128))?"IN":"OUT"))return false;
            }
        }
        return true;
    }
    bool matches(const Transaction &t,u64 hz)const{
        if(!address(t.addr,t.endpoint,t.token))return false;
        for(const auto &c:tx){
            if(c.field=="TRANSACTION.DURATION"){if(!hz || !c.compare(t.span*1e6/hz))return false;}
            else if(c.field=="TRANSACTION.BYTES"){if(!c.compare(t.bytes))return false;}
            else if(c.field=="TRANSACTION.TOKEN"){if(!c.compare(t.token))return false;}
            else if(c.field=="TRANSACTION.REPLY"){if(t.reply==Invalid || !c.compare(t.reply))return false;}
            else if((t.token==c.number || t.data==c.number || t.reply==c.number)==(c.op=="!="))return false;
        }
        return true;
    }
    bool matches(const Observation &e,u64 hz)const{
        if(e.kind==EventKind::Poll){
            if(!address(e.address,e.endpoint))return false;
            for(const auto &c:transfer){
                if(c.field=="POLL.COUNT"){if(!c.compare(e.naks))return false;}
                else if(c.field!="POLL.DURATION" || !hz || !c.compare(e.span*1e6/hz))return false;
            }
            return true;
        }
        if(!e.owner || (tx.isEmpty() && !address(e.address,e.endpoint)))return false;
        for(const auto &c:transfer){
            if(c.field=="TRANSFER.DURATION"){if(!e.timed() || !hz || !c.compare(e.span*1e6/hz))return false;}
            else if(c.field=="TRANSFER.NAK_COUNT"){if(!c.compare(e.naks))return false;}
            else if(c.field=="TRANSFER.BYTES"){if(!c.compare(e.bytes))return false;}
            else if(c.field=="CONTROL.REQUEST" || c.field=="CONTROL.STATUS"){
                if(e.kind!=EventKind::Control || !c.match(c.field=="CONTROL.STATUS"?e.result:e.code))return false;
            }
            else if(e.kind!=EventKind::Scsi || !c.match(c.field=="SCSI.STATUS"?e.result:e.code))return false;
        }
        return true;
    }
    bool matches(const iso::Period &v)const{
        if(!address(v.address,v.endpoint))return false;
        for(const auto &c:media){
            if(c.field=="UAC.SAMPLE_RATE"){
                if(!v.code.startsWith("AUDIO") || !c.compare(v.amount))return false;
            }else{
                if(!v.code.startsWith("FRAME"))return false;
                if(c.field=="UVC.FRAME.ERROR"){
                    if(v.code=="FRAME_PARTIAL" || !c.match(v.code=="FRAME_ERROR"?"TRUE":"FALSE"))return false;
                }else if(!c.match(v.code))return false;
            }
        }
        return true;
    }
};
}
void query(const TrafficReport &report,const iso::Report *iso,const Session *session,
           const QueryOptions &opt,Visitor out,Cancel cancelled){
    Plan plan(opt);
    if(plan.packets){
        require(session,"需要完整归档才能查询原始包");
        for(int page=0;page<session->pages() && !cancelled();++page){
            const auto rows=session->readPage(page);
            for(int i=0;i<rows.size();++i){
                if(!(i%2048) && cancelled())return;
                if(!plan.raw.accepts(rows,i))continue;
                const auto &p=rows.at(i);
                int ep=p.ep>0 && p.token==In?p.ep+128:p.ep;
                out({p.seq,p.seq,u64(p.wireSize()),p.addr,ep,EventKind::Packet,pidName(p.pid)+" · "+p.status(),0,p.tick});
            }
        }
        return;
    }
    if(!plan.media.isEmpty()){
        require(iso,"当前归档无等时分析索引");
        for(int b=0;b<iso->periods.blocks() && !cancelled();++b)
            for(const auto &v:iso->periods.block(b))if(plan.matches(v))out(periodRow(v));
        return;
    }
    const auto edges=opt.fold?busEdges(report,cancelled):QVector<u64>{};
    const auto &tx=report.transactions;
    int current=-1;
    QVector<Transaction> buffer;
    auto range=[&](u64 first,u64 last,u64 owner){
        const TxRange bounds{first,last,owner};
        NakRuns runs(edges,out);
        for(int b=tx.firstBlock(first);b<tx.blocks() && !cancelled();++b){
            if(!tx.overlaps(b,first,last))break;
            if(b!=current){buffer=tx.block(b);current=b;}
            auto it=std::lower_bound(buffer.cbegin(),buffer.cend(),first,
                [](const Transaction &t,u64 seq){return t.last<seq;});
            for(;it!=buffer.cend() && it->first<=last;++it){
                if(!bounds.includes(*it) || !plan.matches(*it,report.hz)){runs.flush();continue;}
                if(opt.fold)runs.push(*it,report.hz);else out(it->row(report.hz));
            }
        }
        runs.flush();
    };
    if(plan.transfer.isEmpty()){range(opt.first,opt.last,opt.owner);return;}
    // Join on the proven owner, not on time alone. A CLEAR_FEATURE may be
    // completely inside a still-open SCSI command on a different endpoint.
    for(int b=0;b<report.events.blocks() && !cancelled();++b){
        for(const auto &e:report.events.block(b)){
            if(!plan.matches(e,report.hz))continue;
            if(plan.tx.isEmpty())out(e);
            else range(e.first,e.last,e.owner);
        }
    }
}
}
