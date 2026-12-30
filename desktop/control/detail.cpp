#include "detail.h"
#include "../traffic.h"
#include <QJsonArray>

namespace uba::control {
QDataStream &operator<<(QDataStream &s,const Record &r){
    const auto &d=r.diagnosis;
    return s<<r.first<<r.last<<r.seq<<r.tick<<r.span<<r.identity<<r.generation<<r.address
            <<r.fields.bytes()<<r.status<<r.confirmed<<r.preview<<d.code<<d.message<<d.sources<<d.warning<<d.candidate;
}
QDataStream &operator>>(QDataStream &s,Record &r){
    auto &d=r.diagnosis;
    QByteArray bytes;
    s>>r.first>>r.last>>r.seq>>r.tick>>r.span>>r.identity>>r.generation>>r.address
     >>bytes>>r.status>>r.confirmed>>r.preview>>d.code>>d.message>>d.sources>>d.warning>>d.candidate;
    r.fields=Fields::decode(bytes);
    return s;
}
namespace {
qint64 indexOf(const TrafficReport &r,u64 packet){
    return r.controlIndex.find(packet,[packet](const Record &x){return x.first==packet || x.seq==packet;});
}
void follow(const TrafficReport &r,u64 start,Detail &out){
    const auto &records=r.controlIndex;
    for(u64 i=start;i<records.size();){
        auto block=records.block(int(i/records.capacity));
        for(int j=int(i%records.capacity);j<block.size();++j,++i){
            const auto &x=block.at(j);
            if(x.generation!=out.row.generation){out.interrupted=true;return;}
            if(x.identity!=out.row.identity)continue;
            if(!out.next)out.next=x;
            if(x.status=="OK"){out.success=x;return;}
        }
    }
    out.interrupted=r.generation!=out.row.generation;
}
void append(Detail &d,const Transaction &t,u64 &consecutiveNaks){
    const auto &q=d.row.fields;
    const int direction=q.size && (q.type&128)?In:Out;
    const int token=t.token==Ping?int(Out):int(t.token);
    const auto stage=t.token==Setup?SetupStage:(q.size && token==direction?DataStage:StatusStage);
    if(stage==DataStage){
        if(!d.dataStart)d.dataStart=t.tick;
        d.dataEnd=t.tick+t.span;d.attempted+=t.bytes;
    }
    if(t.token==Ping){
        if(!d.pings++)d.firstPing=t.tick;
        d.lastPing=t.tick;
    }
    if(t.reply==Nak)d.longestNakRun=qMax(d.longestNakRun,++consecutiveNaks);
    else consecutiveNaks=0;
    if(t.reply!=Invalid){
        if(!d.lastResponse)d.firstResponse=t.tick+t.span;
        d.lastStage=stage;d.lastReply=t.reply;d.lastResponse=t.last;
    }
    if(t.reply==Nak){
        ++d.naks;
        d.pingNaks+=t.token==Ping;d.outNaks+=t.token==Out;
    }
    if(!d.runs.isEmpty()){
        auto &last=d.runs.last();
        if(last.stage==stage && last.reply==Nak)++d.retries;
        if(last.stage==stage && last.token==t.token && last.reply==t.reply && last.bytes==t.bytes && last.data==t.data){
            last.last=t.last;++last.count;return;
        }
    }
    // Keep both ends of an alternating retry storm. Every individual attempt
    // remains accessible through the paged transaction view.
    if(d.runs.size()==24){d.omitted+=d.runs.at(12).count;d.runs.removeAt(12);}
    d.runs.append({stage,t.token,t.data,t.bytes,t.reply,t.first,t.last,1});
}
}
std::optional<Record> lookup(const TrafficReport &r,u64 packet){
    auto i=indexOf(r,packet);
    if(i<0)return {};
    return r.controlIndex.at(i);
}
Detail detail(const TrafficReport &r,u64 packet){
    auto i=indexOf(r,packet);
    require(i>=0,"未找到 EP0 SETUP 和完整、有效的关联 8 B DATA0，请检查丢包或校验异常");
    Detail d;
    d.row=r.controlIndex.at(i);d.hz=r.hz;
    follow(r,i+1,d);
    u64 consecutiveNaks=0;
    const auto &tx=r.transactions;
    for(int k=tx.firstBlock(d.row.first);k<tx.blocks();++k){
        if(!tx.overlaps(k,d.row.first,d.row.last))break;
        const auto rows=tx.block(k);
        for(const auto &t:rows)if(t.owner==d.row.first && !t.endpoint)append(d,t,consecutiveNaks);
    }
    return d;
}
QVector<u64> matches(const TrafficReport &r,const Pattern &pattern){
    QVector<u64> hits;
    for(int k=0;k<r.controlIndex.blocks();++k){
        const auto rows=r.controlIndex.block(k);
        for(const auto &row:rows)if(pattern.matches(row.fields,row.address))hits.append(row.seq);
    }
    std::sort(hits.begin(),hits.end());
    return hits;
}
QJsonObject Record::json(u64 hz)const{
    return {{"token",double(first)},{"data0",double(seq)},{"last",double(last)},{"address",address},
            {"setup",Pattern{fields}.text()},{"code",diagnosis.code},{"name",diagnosis.name()},
            {"status",status},{"requested",fields.size},{"confirmed",confirmed},
            {"preview",QString::fromLatin1(preview.toHex(' ').toUpper())},{"durationUs",hz?span*1e6/hz:0}};
}
QJsonObject Detail::json()const{
    auto obj=row.json(hz);
    QJsonArray stages,sources;
    for(auto n:row.diagnosis.sources)sources.append(double(n));
    const QStringList names{"setup","data","status"};
    for(const auto &run:runs){
        stages.append(QJsonObject{{"stage",names.at(run.stage)},{"token",pidName(run.token)},
            {"first",double(run.first)},{"last",double(run.last)},{"count",double(run.count)},
            {"bytes",run.bytes},{"reply",run.reply==Invalid?QString():pidName(run.reply)}});
    }
    obj["stages"]=stages;obj["omitted"]=double(omitted);
    obj["attempted"]=double(attempted);obj["naks"]=double(naks);obj["retries"]=double(retries);
    obj["pingNaks"]=double(pingNaks);obj["outNaks"]=double(outNaks);
    obj["lastStage"]=names.value(lastStage);obj["lastReply"]=lastReply==Invalid?QString():pidName(lastReply);
    obj["lastResponse"]=double(lastResponse);
    obj["longestNakRun"]=double(longestNakRun);
    if(hz){
        auto us=[this](u64 ticks){return ticks*1e6/hz;};
        if(lastResponse && firstResponse>=row.tick)obj["firstHandshakeUs"]=us(firstResponse-row.tick);
        if(dataStart && dataEnd>=dataStart)obj["dataDurationUs"]=us(dataEnd-dataStart);
        if(pings>1 && lastPing>=firstPing)obj["meanPingIntervalUs"]=us(lastPing-firstPing)/(pings-1);
        if(success && success->tick>=row.tick+row.span)
            obj["nextSuccessDelayUs"]=us(success->tick+success->span-row.tick-row.span);
    }
    obj["diagnosis"]=row.diagnosis.message;obj["warning"]=row.diagnosis.warning;
    obj["sources"]=sources;obj["interrupted"]=interrupted;
    if(next)obj["next"]=next->json(hz);
    if(success)obj["nextSuccess"]=success->json(hz);
    return obj;
}
}
