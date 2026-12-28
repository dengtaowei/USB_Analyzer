#include "iso.h"
#include <QJsonArray>

namespace uba::iso {
QString Stream::title()const{
    return QString("%1   ·   设备 %2   EP%3 %4   ·   %5")
        .arg(fmt.name()).arg(fmt.addr).arg(fmt.endpoint&15).arg(fmt.in()?"IN":"OUT")
        .arg(fmt.iface<0?"接口未知":QString("IF%1 / Alt %2").arg(fmt.iface).arg(fmt.alt));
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
            {"zlp_total",double(s.zlpCount())},{"unknown_zlp",double(s.unknownZlp)},{"startup_zlp",double(s.startZlp)},{"running_zlp",double(s.runZlp)},{"all_zero",double(s.allZero)},
            {"pcm_frames",double(s.samples)},{"misaligned",double(s.misaligned)},
            {"frames",double(s.frames)},{"eof_intervals",double(s.eofIntervals)},{"damaged_frames",double(s.damaged)},{"partial_frames",double(s.partial)},
            {"device_errors",double(s.deviceErrors)},{"header_only",double(s.headerOnly)},
            {"long_intervals",double(s.slow)},{"max_interval_ms",s.maxIntervalMs},
            {"pts_frames",double(s.pts)},{"scr_frames",double(s.scr)},{"feedback_raw",double(s.feedbackRaw)},
            {"feedback_hz",s.feedbackHz},{"first_warning",double(s.firstWarning)},
            {"events_omitted",double(s.omitted)},{"points_omitted",double(s.omittedPoints)}
        };
        if(f.kind==Kind::Audio)j["audio"]=s.audio.summary(f,hz);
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
QJsonObject Audio::summary(const Format &f,u64 hz)const{
    QJsonObject j{{"frames",double(pcm.frames)},{"channels",levelsJson(pcm.total,f)},{"gaps",double(pcm.gaps.size())},
        {"full",timing.full.json(f,hz)},{"active",timing.active.json(f,hz)},{"leading_zlp",double(timing.leading)},
        {"unanchored_frames",double(timing.unanchoredFrames)},{"unanchored_services",double(timing.unanchoredServices)},
        {"capture_breaks",double(timing.captureBreaks)},{"segments",double(timing.segments)},{"checksum_errors",double(timing.checksumErrors)},{"capture_gaps",double(timing.captureGaps)},
        {"first_data",double(timing.firstData)},{"first_pcm",double(timing.firstPcm)},{"first_pcm_tick",double(timing.firstPcmTick)},
        {"activation_seq",double(timing.activation)},{"controls",controls.historyJson(f)},{"state",controls.stateJson(f)}};
    QJsonObject anchors;
    for(auto i=pcm.firstByReason.cbegin();i!=pcm.firstByReason.cend();++i)anchors[i.key()]=i->json(hz);
    j["first_by_reason"]=anchors;
    if(!error.isEmpty())j["error"]=error;
    if(timing.activation){
        auto latency=[&](QString key,u64 tick){if(tick>=timing.activationTick)j[key]=double(tick-timing.activationTick)*1000/hz;};
        latency("token_ms",timing.firstTokenTick);latency("data_ms",timing.firstDataTick);latency("pcm_ms",timing.firstPcmTick);
    }
    return j;
}
}
