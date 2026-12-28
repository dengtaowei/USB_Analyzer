#include "survey.h"
#include <QJsonObject>
#include <algorithm>

namespace uba::iso {
void EndpointSurvey::accept(const Packet &p,u64 slot,u64 clockHz){
    if(p.bad() || (p.speed!=1 && p.speed!=2))return;
    result.speeds|=1<<p.speed;
    if(p.addr<1)return;
    if(p.tokenPid())result.addresses[p.addr]|=1<<p.speed;
    if(p.ep<=0 || (p.token!=In && p.token!=Out))return;
    const int ep=p.ep+(p.token==In?128:0);
    const int key=(p.speed*128+p.addr)*256+ep;
    if(p.tokenPid()){
        tokenTick=p.tick;
        auto &c=entries[key].observed;
        c.address=p.addr;c.endpoint=ep;c.speed=p.speed;
        return;
    }
    // Only count decoder-linked DATA, never a NAK, an orphan or a bad CRC.
    if(!p.data() || p.seq!=p.tokenSeq+1 || p.payloadSize()<0 || p.payloadSize()>(p.speed==2?1024:1023))return;
    auto it=entries.find(key);
    if(it==entries.end())return;
    auto &e=it.value();
    auto &c=e.observed;
    ++c.packets;++c.lengths[p.payloadSize()];
    const bool continuous=e.segment==segment && tokenTick>e.tick;
    const int quantum=p.speed==2?8000:1000;
    int distance=0;
    if(continuous){
        if(slot && e.slot)distance=int(qMin<u64>(slot-e.slot,32769));
        else if(clockHz)distance=qRound(qMin(32769.,double(tokenTick-e.tick)*quantum/clockHz));
    }
    if(continuous && !distance){
        e.burst=qMin(3,e.burst+1);
    }else{
        if(distance>0 && distance<=32768 && (e.cadence.size()<64 || e.cadence.contains(distance))){
            auto &sample=e.cadence[distance];
            ++sample.count;sample.ticks+=tokenTick-e.tick;
        }
        e.segment=segment;e.slot=slot;e.tick=tokenTick;e.burst=1;
    }
    c.transactions=qMax(c.transactions,qMin(p.speed==2?3:1,e.burst));
}

SurveyResult EndpointSurvey::finish(u64 hz) const{
    SurveyResult out=result;
    for(const auto &e:entries){
        auto c=e.observed;
        // Use the modal service spacing. Missing services must not stretch
        // the nominal period, and several HS transactions may share a slot.
        auto best=e.cadence.cend();
        for(auto i=e.cadence.cbegin();i!=e.cadence.cend();++i)
            if(best==e.cadence.cend() || i->count>best->count)best=i;
        if(best!=e.cadence.cend() && hz){
            c.periodUs=1e6*best->ticks/best->count/hz;
            for(int b=1;b<=16;++b)if((1<<(b-1))==best.key())c.interval=b;
        }
        out.candidates.append(c);
    }
    std::stable_sort(out.candidates.begin(),out.candidates.end(),
                     [](const Candidate &a,const Candidate &b){return a.packets>b.packets;});
    return out;
}

QJsonArray SurveyResult::json() const{
    QJsonArray rows;
    for(const auto &c:candidates){
        QJsonObject lengths,recommended;
        for(auto i=c.lengths.cbegin();i!=c.lengths.cend();++i)
            lengths[QString::number(i.key())]=double(i.value());
        if(c.interval)recommended["interval"]=c.interval;
        if(c.maxPacket())recommended["max_packet"]=c.maxPacket();
        if(c.transactions)recommended["transactions"]=c.transactions;
        QJsonObject row{{"address",c.address},{"endpoint",c.endpoint},{"direction",c.endpoint&128?"IN":"OUT"},
            {"speed",c.speed==2?"HS":"FS"},{"packets",double(c.packets)},{"lengths",lengths},
            {"recommended",recommended}};
        if(c.periodUs)row["period_us"]=c.periodUs;
        rows.append(row);
    }
    return rows;
}
}
