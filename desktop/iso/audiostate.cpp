#include "audiostate.h"
#include <QSet>

namespace uba::iso {
static QString name(AudioRequest type){
    switch(type){
    case AudioRequest::Interface:return "SET_INTERFACE";
    case AudioRequest::SampleRate:return "SAMPLE_RATE";
    case AudioRequest::ClockRate:return "CLOCK_RATE";
    case AudioRequest::Mute:return "MUTE";
    case AudioRequest::Volume:return "VOLUME";
    case AudioRequest::AutoGain:return "AUTO_GAIN";
    case AudioRequest::Gain:return "GAIN";
    }
    Q_UNREACHABLE();
}
static QString name(Attribute attr){
    switch(attr){
    case Attribute::Current:return "current";
    case Attribute::Min:return "min";
    case Attribute::Max:return "max";
    case Attribute::Resolution:return "resolution";
    case Attribute::Range:return "range";
    }
    Q_UNREACHABLE();
}
bool AudioControlEvent::affects(const Format &f)const{
    if(address!=f.addr)return false;
    if(type==AudioRequest::SampleRate)return f.version==1 && endpoint==f.endpoint;
    if(type==AudioRequest::ClockRate)return f.version==2 && (!f.clock || entity==f.clock);
    return true; // Feature units are device context, routing may be unknown.
}
QJsonObject AudioControlEvent::json()const{
    QJsonObject o{{"address",address},{"seq",double(seq)},{"end_seq",double(last)},
        {"tick",double(tick)},{"completed_tick",double(completedTick)},{"status",status},
        {"action",read?"read":"write"},{"request",request},{"code",name(type)}};
    if(iface>=0)o["interface"]=iface;
    if(alt>=0)o["alt"]=alt;
    if(endpoint>=0)o["endpoint"]=endpoint;
    if(entity){
        o["entity"]=entity;o["channel"]=channel;
        o["mapping"]=descriptor?"descriptor":"unconfirmed";
    }
    if(type!=AudioRequest::Interface)o["attribute"]=name(attribute);
    if(raw){
        o["raw"]=*raw;
        if(type==AudioRequest::Volume || type==AudioRequest::Gain)o["db"]=*raw/256.;
    }
    if(!ranges.isEmpty()){
        QJsonArray rows;
        for(auto r:ranges)rows.append(QJsonObject{{"min",r.minimum},{"max",r.maximum},{"resolution",r.resolution}});
        o["ranges"]=rows;
    }
    return o;
}
void AudioControlState::accept(const AudioControlEvent &e){
    if(history.size()>=256)history.removeFirst();
    history.append(e);
    if(!e.completed || (e.alt<0 && !e.raw && e.ranges.isEmpty()))return;
    if(e.rate() && e.raw && (*e.raw<=0 || *e.raw>10000000))return;
    Key key{e.type,e.endpoint,e.iface,e.entity,e.channel,e.attribute};
    // A corrupt trace must not grow the entity/channel table indefinitely.
    if(current.size()>=4096 && !current.contains(key)){overflow=true;return;}
    current.insert(key,e);
}
int AudioControlState::effectiveRate(const Format &f)const{
    if(f.version==1){
        auto i=current.constFind(Key{AudioRequest::SampleRate,f.endpoint,-1,0,0,Attribute::Current});
        if(i!=current.cend())return int(*i->raw);
    }else if(f.clock){
        for(const auto &e:current)
            if(e.type==AudioRequest::ClockRate && e.descriptor && e.entity==f.clock &&
               e.attribute==Attribute::Current && e.raw)return int(*e.raw);
    }
    return f.rate;
}
QJsonArray AudioControlState::historyJson(const Format &f)const{
    QJsonArray rows;
    for(const auto &e:history)if(e.affects(f))rows.append(e.json());
    return rows;
}
QJsonObject AudioControlState::stateJson(const Format &f)const{
    QJsonObject state{{"mute","unknown"},{"volume","unknown"},{"gain","unknown"}};
    if(overflow)state["incomplete"]=true;
    QSet<QString> seen;
    for(const auto &e:current){
        if(!e.affects(f))continue;
        if(e.type==AudioRequest::Interface){
            state[QString("IF%1").arg(e.iface)]=e.alt;
            continue;
        }
        const auto key=name(e.type).toLower();
        state[key+QString("/%1/%2/%3/%4").arg(e.iface).arg(e.entity).arg(e.channel).arg(name(e.attribute))]=e.json();
        if(e.attribute!=Attribute::Current || e.channel || !e.raw)continue;
        // Retain the device-level scalar for compatibility only if unambiguous.
        if(seen.contains(key) || overflow)state[key]="unknown";
        else state[key]=*e.raw;
        seen.insert(key);
        if(!e.rate())state[key+"_scope"]="device";
    }
    return state;
}
}
