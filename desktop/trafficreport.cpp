#include "traffic.h"
#include <QJsonArray>

namespace uba {
QDataStream &operator<<(QDataStream &s,const Observation &r){
    return s<<r.first<<r.last<<r.bytes<<r.address<<r.endpoint<<r.kind<<r.summary<<r.owner<<r.tick<<r.span<<r.naks<<r.code<<r.result;
}
QDataStream &operator>>(QDataStream &s,Observation &r){
    return s>>r.first>>r.last>>r.bytes>>r.address>>r.endpoint>>r.kind>>r.summary>>r.owner>>r.tick>>r.span>>r.naks>>r.code>>r.result;
}
QDataStream &operator<<(QDataStream &s,const Transaction &t){
    return s<<t.first<<t.last<<t.owner<<t.tick<<t.span<<t.bytes<<t.addr<<t.endpoint<<t.token<<t.data<<t.reply<<t.flags;
}
QDataStream &operator>>(QDataStream &s,Transaction &t){
    return s>>t.first>>t.last>>t.owner>>t.tick>>t.span>>t.bytes>>t.addr>>t.endpoint>>t.token>>t.data>>t.reply>>t.flags;
}
Observation Transaction::row(u64 hz)const{
    QString text=pidName(token);
    if(data!=Invalid)text+=" → "+pidName(data);
    if(reply!=Invalid)text+=" → "+pidName(reply);
    else text+=flags&Iso?" · ISO":flags&Unknown?" · 类型未知":" · 未见应答";
    if(flags&Inferred)text+=" · 推断";
    if(flags&Sliced)text+=" · 截短";
    if(flags&Broken)text+=" · 采集边界或坏包";
    Q_UNUSED(hz);
    return {first,last,bytes,addr,endpoint,EventKind::Transaction,text,owner,tick,span,u64(reply==Nak)};
}
QString Observation::label()const{
    switch(kind){
    case EventKind::Endpoint:return "端点";
    case EventKind::Control:return "控制";
    case EventKind::Scsi:return "SCSI";
    case EventKind::Data:return "数据";
    case EventKind::Partial:return "未完成";
    case EventKind::Unconfirmed:return "未确认";
    case EventKind::Retry:return "重试";
    case EventKind::Toggle:return "Toggle";
    case EventKind::ReceiveError:return "接收异常";
    case EventKind::Stall:return "STALL";
    case EventKind::Gap:return "采集边界";
    case EventKind::Bus:return "BUS";
    case EventKind::Transaction:return "事务";
    case EventKind::Poll:return "轮询汇总";
    case EventKind::NakRun:return "NAK ×"+QString::number(naks);
    case EventKind::Packet:return "原始包";
    case EventKind::Audio:return "UAC";
    case EventKind::Video:return "UVC";
    case EventKind::Unknown:return {};
    }
    return {};
}
bool Observation::abnormal()const{
    switch(kind){
    case EventKind::Control:case EventKind::Scsi:return result!="OK";
    case EventKind::Partial:case EventKind::Unconfirmed:case EventKind::Retry:
    case EventKind::Toggle:case EventKind::ReceiveError:case EventKind::Stall:
    case EventKind::Gap:return true;
    default:return false;
    }
}
QJsonObject Observation::json(u64 hz)const{
    QJsonObject j{{"first",QString::number(first)},{"last",QString::number(last)},
        {"address",address},{"endpoint",endpoint},{"owner",QString::number(owner)},
        {"bytes",double(bytes)},{"group",label()},{"summary",summary},{"nakCount",double(naks)}};
    if(timed()){
        j["tick"]=QString::number(tick);j["spanTicks"]=double(span);
        if(hz)j["durationUs"]=double(span)*1e6/hz;
    }
    if(!code.isEmpty())j["code"]=code;
    if(!result.isEmpty())j["status"]=result;
    return j;
}
void TrafficReport::record(Observation row){events.append(std::move(row));}
qint64 TrafficReport::transferAt(u64 owner)const{
    if(!owner)return -1;
    return events.find(owner,[=](const auto &e){return e.owner==owner;});
}
qint64 TrafficReport::transactionAt(u64 seq)const{
    return transactions.find(seq,[=](const auto &t){return t.first<=seq && seq<=t.last;});
}
QJsonObject TrafficReport::json(u64 page,int limit)const{
    QJsonObject obj;
#define COUNTER(key) obj[#key]=double(key)
    COUNTER(summarizedNak);COUNTER(attempts);COUNTER(accepted);COUNTER(bytes);COUNTER(naks);COUNTER(stalls);
    COUNTER(nyets);COUNTER(controls);COUNTER(failedControls);COUNTER(iso);COUNTER(inferred);COUNTER(unknown);
    COUNTER(unresolved);COUNTER(retries);COUNTER(duplicates);COUNTER(errors);COUNTER(gaps);
    COUNTER(truncated);COUNTER(commands);COUNTER(failedCommands);
#undef COUNTER
    auto entry=[this](const Observation &e){return e.json(hz);};
    auto slice=[&](const auto &index,auto visit){
        const u64 start=page*limit,end=qMin(start+limit,index.size());
        for(u64 i=start;i<end;){
            auto rows=index.block(int(i/index.capacity));
            int pos=int(i%index.capacity);
            while(pos<rows.size() && i<end){visit(rows.at(pos++));++i;}
        }
    };
    QJsonArray ev,tx,eps,trees;
    for(const auto &e:endpoints)eps.append(entry(e));
    slice(events,[&](const auto &e){ev.append(entry(e));});
    slice(transactions,[&](const auto &t){
        auto j=entry(t.row(hz));
        j["tick"]=QString::number(t.tick);j["spanTicks"]=double(t.span);
        j["token"]=pidName(t.token);
        if(t.data!=Invalid)j["dataPid"]=pidName(t.data);
        if(t.reply!=Invalid)j["reply"]=pidName(t.reply);
        tx.append(j);
    });
    slice(history,[&](const auto &d){trees.append(d.tree().json());});
    for(int i=0;i<devices.size();++i)
        if((history.size()+i)/limit==page)trees.append(devices.at(i).tree().json());
    obj["page"]=double(page);obj["limit"]=limit;
    obj["eventCount"]=double(events.size());obj["transactionCount"]=double(transactions.size());
    obj["deviceCount"]=double(history.size()+devices.size());
    obj["events"]=ev;obj["transactions"]=tx;obj["endpoints"]=eps;obj["devices"]=trees;
    return obj;
}
}
