#include "controlpipe.h"
#include <QtEndian>

namespace uba {
QString Request::status()const{
    switch(outcome){
    case Outcome::Completed:return "OK";
    case Outcome::Stalled:return "STALL";
    case Outcome::Interrupted:return "INTERRUPTED";
    case Outcome::Gap:return "GAP";
    case Outcome::Incomplete:return "INCOMPLETE";
    case Outcome::Pending:return "PENDING";
    }
    return {};
}
QMap<int,Request> ControlPipe::drain(Request::Outcome reason){
    QMap<int,Request> closed;
    closed.swap(pending);data={};
    for(auto &r:closed)r.outcome=reason;
    return closed;
}
std::optional<Request> ControlPipe::feed(const Packet &p){
    using Outcome=Request::Outcome;
    if(p.bad()){reset();return {};}
    if(p.ep || p.addr<0)return {};
    auto it=pending.find(p.addr);
    auto close=[&](Outcome reason)->std::optional<Request>{
        if(it==pending.end())return {};
        auto r=std::move(it.value());
        pending.erase(it);data={};
        r.outcome=reason;
        return r;
    };
    if(p.pid==Setup){
        setupTick=p.tick;data={};
        return close(Outcome::Interrupted);
    }
    if(p.isSetup() && !p.original && p.tokenSeq && p.seq==p.tokenSeq+1){
        Request r;
        const auto b=p.raw.constData()+1;
        r.first=p.tokenSeq;r.seq=p.seq;r.tick=p.tick;r.tokenTick=setupTick;
        r.last=p.seq;r.lastTick=p.tick;
        r.type=quint8(b[0]);r.request=quint8(b[1]);
        r.value=qFromLittleEndian<quint16>(b+2);
        r.index=qFromLittleEndian<quint16>(b+4);
        r.size=qFromLittleEndian<quint16>(b+6);
        pending[p.addr]=r;data=p;
        return {};
    }
    if(it==pending.end())return {};
    it->last=p.seq;it->lastTick=p.tick;
    if(p.pid==Stall)return close(Outcome::Stalled);
    if(p.pid==Nak)++it->naks;
    // A sliced payload must never be read as a contiguous descriptor.
    if(p.original)return close(Outcome::Gap);
    if(p.data()){data=p;return {};}
    if((p.pid!=Ack && !(p.pid==Nyet && p.token==Out)) || !p.tokenSeq ||
       data.seq+1!=p.seq || data.addr!=p.addr || data.tokenSeq!=p.tokenSeq)return {};
    if(data.isSetup() && p.pid==Ack && data.seq==it->seq){
        it->setupAck=true;
        return {};
    }
    if(!it->setupAck)return close(Outcome::Incomplete);
    const int direction=it->size && (it->type&128)?In:Out;
    if(p.token!=direction){
        const bool status=p.pid==Ack && data.pid==Data1 && data.raw.size()==3 &&
            p.token==(direction==In?Out:In) &&
            (direction==In?it->hasData:it->body.size()==it->size);
        return close(status?Outcome::Completed:Outcome::Incomplete);
    }
    if(!it->size || data.pid!=it->next || data.payloadSize()>it->size-it->body.size())
        return close(Outcome::Incomplete);
    if(it->request==6 && (it->type&0xe0)==0x80 && data.payloadSize())
        it->packets[it->body.size()]=data.seq;
    it->hasData=true;
    it->body.append(data.raw.constData()+1,data.payloadSize());
    it->next=it->next==Data1?Data0:Data1;
    return {};
}
}
