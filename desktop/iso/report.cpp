#include "iso.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QFile>
#include <QSet>

namespace uba::iso {
QString Format::name()const{
    switch(kind){
    case Kind::Video:return "UVC";
    case Kind::Audio:return version==2?"UAC2":"UAC1";
    case Kind::Feedback:return "Feedback";
    default:return "ISO";
    }
}
QString Stream::title()const{
    return QString("%1   ·   设备 %2   EP%3 %4   ·   IF%5 / Alt %6")
        .arg(fmt.name()).arg(fmt.addr).arg(fmt.endpoint&15).arg(fmt.in()?"IN":"OUT")
        .arg(fmt.iface).arg(fmt.alt);
}
double Report::sofPpm()const{
    return sofTicks?(double(sofNominalNs)*hz/1e9/sofTicks-1)*1e6:0;
}
QJsonObject Report::json() const {
    QJsonArray all;
    for(const auto &s:streams){
        auto &f=s.fmt;
        QJsonObject j{
            {"kind",f.name()},{"manual",f.manual},{"address",f.addr},{"endpoint",f.endpoint},
            {"interface",f.iface},{"alt",f.alt},{"speed",f.speed==2?"HS":"FS"},
            {"interval",f.interval},{"period_us",1e6*f.period()/f.quantum()},
            {"max_packet",f.maxPacket},{"transactions",f.transactions},{"sync",f.sync},{"usage",f.usage},
            {"encoding",f.encoding},{"width",f.width},{"height",f.height},{"frame_interval_100ns",double(f.frame100ns)},
            {"sample_rate",f.rate},{"channels",f.channels},{"slot_bytes",f.slot},{"bits",f.bits},
            {"pcm",f.pcm},{"clock_source",f.clock},{"first_token",double(s.first)},{"last_token",double(s.last)},
            {"services",double(s.services)},{"tokens",double(s.tokens)},{"valid_data",double(s.packets)},
            {"bytes",double(s.bytes)},{"missing_slots",double(s.missing)},{"without_data",double(s.noData)},
            {"invalid",double(s.invalid)},{"uncertain",double(s.uncertain)},
            {"sliced",double(s.sliced)},
            {"startup_zlp",double(s.startZlp)},{"running_zlp",double(s.runZlp)},{"all_zero",double(s.allZero)},
            {"pcm_frames",double(s.samples)},{"misaligned",double(s.misaligned)},
            {"frames",double(s.frames)},{"eof_intervals",double(s.eofIntervals)},{"damaged_frames",double(s.damaged)},{"partial_frames",double(s.partial)},
            {"device_errors",double(s.deviceErrors)},{"header_only",double(s.headerOnly)},
            {"long_intervals",double(s.slow)},{"max_interval_ms",s.maxIntervalMs},
            {"pts_frames",double(s.pts)},{"scr_frames",double(s.scr)},{"feedback_raw",double(s.feedbackRaw)},
            {"feedback_hz",s.feedbackHz},{"first_warning",double(s.firstWarning)},
            {"events_omitted",double(s.omitted)},{"points_omitted",double(s.omittedPoints)}
        };
        if(s.rateTicks)j[f.kind==Kind::Video?"fps":"measured_hz"]=s.rate(hz);
        if(f.kind==Kind::Audio && s.busTicks)j["bus_hz"]=s.nominalRate();
        QJsonObject hist;
        for(auto it=s.lengths.cbegin();it!=s.lengths.cend();++it)hist[QString::number(it.key())]=double(it.value());
        j["lengths"]=hist;
        QJsonArray events,points;
        for(auto &e:s.events){
            QJsonObject event{
            {"code",e.code},{"seq",double(e.seq)},{"end_seq",double(e.endSeq)},{"tick",double(e.tick)},
            {"sof_seq",double(e.sof)},{"frame",e.frame},{"micro",e.micro},{"value",e.amount},
            {"delta_ms",e.deltaMs},{"note",e.note},{"warning",e.warning}};
            if(e.fid>=0){
                event["fid"]=e.fid;event["end_tick"]=double(e.endTick);
                if(e.pts>=0)event["pts"]=double(e.pts);
                if(e.scr>=0){event["scr"]=double(e.scr);event["scr_sof"]=e.scrSof;}
            }
            events.append(event);
        }
        for(auto &p:s.points)points.append(QJsonObject{
            {"tick",double(p.tick)},{"seq",double(p.seq)},{"valid",p.valid},{"rate",p.rate},
            {f.kind==Kind::Audio?"max_deviation_us":"interval_ms",
             !p.valid || p.intervalMs<0?QJsonValue(QJsonValue::Null):QJsonValue(f.kind==Kind::Audio?p.intervalMs*1000.:p.intervalMs)},
            {f.kind==Kind::Audio?"pcm_frames":"frame_bytes",p.size}});
        j["events"]=events;j["points"]=points;all.append(j);
    }
    QJsonObject root{{"tick_hz",double(hz)},{"streams",all},{"boundaries",double(interruptions)},
        {"filtered_spans",double(folds)},{"configuration_reads",double(configs)},{"omitted_streams",double(omittedStreams)}};
    QJsonArray breaks;
    for(const auto &g:timeline.breaks){
        QJsonArray evidence;
        for(int kind=1;kind<=4;++kind)if(g.has(kind))
            evidence.append(QStringList{"","reset","suspend","resume","hs_blind"}.at(kind));
        breaks.append(QJsonObject{{"start_tick",double(g.first)},{"end_tick",double(g.last)},
            {"before_seq",double(g.previousSeq)},{"after_seq",double(g.seq)},
            {"reason",g.reason()},{"overlap",evidence}});
    }
    root["timeline"]=QJsonObject{{"sof_breaks",breaks},{"correlated",timeline.correlated},
        {"omitted_breaks",double(timeline.omitted)},{"omitted_intervals",double(timeline.unmatchedIntervals)},
        {"capture_gaps",double(gaps)},{"clock_losses",double(clockLosses)},{"truncations",double(truncations)},
        {"packet_errors",double(packetErrors)},{"resets",double(resets)}};
    if(sofTicks)root["sof_ppm"]=sofPpm();
    return root;
}
QVector<Format> readProfile(const QString &path){
    QFile file(path);
    require(file.open(QIODevice::ReadOnly) && file.size()<=65536,"无法读取等时端点配置");
    auto array=QJsonDocument::fromJson(file.readAll()).array();
    require(!array.isEmpty() && array.size()<=32,"配置应为 1 至 32 个端点的 JSON 数组");
    QSet<int> used;
    QVector<Format> result;
    for(auto v:array){
        auto o=v.toObject();
        Format f;f.manual=true;
        auto read=[&](QString key,int min,int max,int fallback=-1){
            int n=o.contains(key)?o[key].toInt(-1):fallback;
            require(n>=min && n<=max,"端点配置字段无效 "+key);
            return n;
        };
        f.addr=read("address",1,127);f.endpoint=read("endpoint",1,143);
        require(!(f.endpoint&112) && (f.endpoint&15) && !used.contains(f.key()),"端点地址无效或重复");
        used.insert(f.key());
        auto speed=o["speed"].toString("HS");
        require(speed=="HS" || speed=="FS","速度应为 HS 或 FS");f.speed=speed=="HS"?2:1;
        f.interval=read("interval",1,16);f.maxPacket=read("max_packet",1,f.speed==2?1024:1023);
        f.transactions=read("transactions",1,f.speed==2?3:1,1);
        QString kind=o["kind"].toString();
        if(kind=="UVC"){
            f.kind=Kind::Video;f.encoding=o["encoding"].toString();
            f.frame100ns=read("frame_interval_100ns",0,100000000,0);
            f.width=read("width",0,65535,0);f.height=read("height",0,65535,0);
        }else if(kind=="UAC1" || kind=="UAC2"){
            f.kind=Kind::Audio;f.pcm=true;f.version=kind=="UAC2"?2:1;
            f.channels=read("channels",1,255);f.slot=read("slot_bytes",1,8);
            f.bits=read("bits",1,f.slot*8,f.slot*8);f.rate=read("sample_rate",0,10000000,0);
        }else if(kind=="Feedback")f.kind=Kind::Feedback;
        else require(kind=="ISO","未知等时流类型");
        result.append(f);
    }
    return result;
}
}
