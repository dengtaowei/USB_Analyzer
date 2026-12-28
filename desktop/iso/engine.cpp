#include "control.h"
#include "track.h"
#include <algorithm>

namespace uba::iso {
struct Analyzer::Impl {
    Report report;
    Control ep0;
    EndpointSurvey survey;
    QMap<int,Track> tracks;
    Stamp sof;
    u64 slot=0;
    int pending=-1;
    BusTimeline timeline;
    QMap<int,Format> manual;
    void observe(const AudioControlEvent &event);
    explicit Impl(const QVector<Format> &preset){
        ep0.observed=[this](const AudioControlEvent &event){observe(event);};
        ep0.close=[this](int addr,int iface){
            for(auto i=tracks.begin();i!=tracks.end();){
                auto &s=report.streams[i->index];
                if(!s.fmt.manual && s.fmt.addr==addr && (iface<0 || s.fmt.iface==iface)){
                    i->finish(s);
                    i=tracks.erase(i);
                }else ++i;
            }
        };
        ep0.open=[this](const Format &f){open(f);};
        ep0.configured=[this]{report.configs++;};
        ep0.control=[this](int addr,int ep,Kind kind,QString code,double value,QString note,u64 seq,u64 tick){
            // Device context only. A control may fan out through several mixers.
            for(auto &t:tracks){
                auto &s=report.streams[t.index];
                if(s.fmt.addr==addr && s.fmt.kind==kind && (ep<0 || s.fmt.endpoint==ep)){
                    Stamp at;at.seq=seq;at.tick=tick;
                    t.event(s,at,code,value,note,false);
                }
            }
        };
        for(auto &f:preset){manual[f.key()]=f;open(f);}
    }
    void open(const Format &f){
        if(tracks.contains(f.key()))return;
        if(report.streams.size()>=128){report.omittedStreams++;return;}
        Track t;t.index=report.streams.size();t.hz=report.hz;t.trusted=!f.manual && f.kind!=Kind::Audio;
        t.periods=&report.periods;
        Stream s;s.fmt=f;
        if(f.kind==Kind::Audio){
            s.audio.controls=ep0.audio(f.addr);
            s.fmt.rate=s.audio.controls.effectiveRate(f);
            s.audio.error=formatError(s.fmt);
        }
        report.streams.append(s);
        tracks.insert(f.key(),t);
    }
    Stamp stamp(u64 seq,u64 tick) const {
        Stamp a=sof; a.seq=seq;a.tick=tick;a.slot=slot;return a;
    }
    void cut(u64 seq,u64 tick,BoundaryReason reason,int nextFrame=-1){
        if(reason==BoundaryReason::Filtered)report.folds++;else report.interruptions++;
        const bool reset=reason==BoundaryReason::Reset;
        const bool cadence=reason==BoundaryReason::SofGap;
        Stamp edge=stamp(seq,tick);
        if(cadence){
            // Locate opens the returning SOF. Its frame belongs to the new
            // chain. HS microframe phase is unknown until the next rollover.
            edge.sof=seq;edge.frame=nextFrame;edge.micro=timeline.micro();
        }else timeline.boundary();
        for(auto &t:tracks)t.boundary(report.streams[t.index],edge,reason);
        survey.boundary();
        ep0.reset(reset);
        if(reset){
            tracks.clear();
            for(const auto &f:manual)open(f);
        }
        pending=-1;sof={};
    }
    void nextSof(const Packet &p){
        if(!timeline.sof(p,report.hz)){
            cut(p.seq,p.tick,BoundaryReason::SofGap,p.frame);
        }else if(sof.sof){
            report.sofTicks+=p.tick-sof.tick;
            report.sofNominalNs+=1000000000u/(p.speed==2?8000:1000);
        }
        for(auto &t:tracks)if(t.batch.tokens)t.service(report.streams[t.index]);
        sof={p.seq,p.tick,p.seq,++slot,p.frame,timeline.micro()};
        pending=-1;
    }
    void invalid(const Packet &p){
        ++report.packetErrors;
        cut(p.seq,p.tick,BoundaryReason::PacketError);
    }
    void accept(const Packet &p){
        survey.accept(p,sof.sof?slot:0,report.hz);
        if(p.pid==Sof){
            if(p.bad() || p.frame<0)invalid(p);
            else nextSof(p);
            return;
        }
        int key=pending;pending=-1;
        if(p.bad())ep0.reset(false);
        if(p.ep==0){ep0.feed(p);return;}
        if(tracks.isEmpty())return;
        if((p.pid==In || p.pid==Out) && p.ep>0){
            key=p.addr*256+p.ep+(p.pid==In?128:0);
            auto it=tracks.find(key);
            if(it==tracks.end())return;
            auto &t=it.value();
            auto &s=report.streams[t.index];
            if(s.fmt.speed!=p.speed || (!sof.sof && s.fmt.kind!=Kind::Audio)){
                if(!s.uncertain)t.boundary(s,stamp(p.seq,p.tick),BoundaryReason::NoSof);
                return;
            }
            t.hz=report.hz;
            auto &b=t.batch;
            // A new token can establish a transaction without establishing a
            // SOF. Never combine independent single-transaction services.
            if(!sof.sof && b.tokens && s.fmt.transactions==1)t.service(s);
            if(!b.tokens)b.at=stamp(p.seq,p.tick);
            t.inCaptureGap=false;
            if(!s.tokens)s.audio.timing.firstTokenTick=p.tick;
            if(b.tokens<3)b.parts[b.tokens].token=p.seq;
            b.tokens++;s.tokens++;pending=key;
            return;
        }
        if(key>=0 && tracks.contains(key)){
            auto &t=tracks[key];
            auto &s=report.streams[t.index];
            auto &b=t.batch;
            if(!p.data() || p.bad() || p.ep<0 || p.tokenSeq+1!=p.seq){
                if(p.bad() || p.data() || p.handshake()){
                    if(p.bad()){
                        ++s.audio.timing.checksumErrors;++report.packetErrors;b.end=p.seq;b.checksum=true;
                    }
                    b.invalid=p.bad() || p.data() || b.invalid;
                    t.event(s,stamp(p.seq,p.tick),p.bad()?"PACKET_ERROR":"UNEXPECTED",0,p.status());
                }
                return;
            }
            int n=p.payloadSize();
            if(!s.audio.timing.firstData){s.audio.timing.firstData=p.seq;s.audio.timing.firstDataTick=p.tick;}
            if(b.tokens<=3){
                auto &part=b.parts[b.tokens-1];part.data=p.seq;part.tick=p.tick;part.bytes=n;
            }
            b.end=p.seq;
            s.packets++;s.bytes+=n;s.lengths[n]++;
            if(b.packets>=s.fmt.transactions || n>s.fmt.maxPacket)b.invalid=true;
            else{
                b.ids[b.packets]=p.pid;
                // Track logical length independently. Never stitch disjoint
                // chunks into a header, image signature or PCM sample.
                b.logical+=n;
                if(!b.sliced)b.payload.append(p.raw.constData()+1,p.prefixSize());
                if(p.original){
                    b.sliced=true;b.tail=p.suffix;++s.sliced;
                }else if(b.sliced)b.tail=(b.tail+p.raw.mid(1,n)).right(16);
            }
            ++b.packets;
            // Without a SOF, only a complete PID sequence from the configured
            // maximum can unambiguously establish a high-bandwidth group.
            if(!b.at.sof && b.packets==s.fmt.transactions)t.service(s);
        }else if(p.bad() && p.ep<0){
            // Corrupt tokens cannot safely be attributed to an endpoint.
            invalid(p);
        }
    }
};
void Analyzer::Impl::observe(const AudioControlEvent &event){
    const bool switched=event.type==AudioRequest::Interface && event.completed;
    const auto &state=ep0.audio(event.address);
    QVector<Format> restart;
    for(auto it=tracks.begin();it!=tracks.end();){
        auto &s=report.streams[it->index];
        auto &f=s.fmt;
        if(f.kind!=Kind::Audio || !event.affects(f)){++it;continue;}
        const int rate=state.effectiveRate(f);
        const bool split=event.rate() && f.rate && rate!=f.rate && s.tokens;
        const bool reselect=switched && f.iface==event.iface && (f.alt!=event.alt || s.tokens);
        if(!split)s.audio.controls=state;
        if(split || reselect){
            it->finish(s);
            if(split || f.alt==event.alt)restart.append(f);
            it=tracks.erase(it);
        }else{
            if(event.rate())f.rate=rate;
            ++it;
        }
    }
    for(const auto &f:restart)open(f);
    if(!switched)return;
    for(const auto &f:manual)
        if(f.addr==event.address && f.iface==event.iface && f.alt==event.alt)open(f);
    for(auto &t:tracks){
        auto &s=report.streams[t.index];
        const auto &f=s.fmt;
        if(f.addr!=event.address || f.iface!=event.iface || f.alt!=event.alt || f.kind!=Kind::Audio)continue;
        t.trusted=true;
        s.audio.timing.activation=event.seq;
        s.audio.timing.activationTick=event.completedTick;
    }
}
Analyzer::Analyzer(const QVector<Format> &preset):impl(new Impl(preset)){}
Analyzer::~Analyzer()=default;
void Analyzer::accept(const Packet &p,u64 hz){
    impl->report.hz=hz;
    impl->accept(p);
}
void Analyzer::busInterval(const BusInterval &row){impl->timeline.observe(row);}
void Analyzer::boundary(u64 seq,u64 tick,int kind){
    auto &r=impl->report;
    switch(kind){
    case 2: ++r.resets; impl->cut(seq,tick,BoundaryReason::Reset);break;
    case 3: impl->cut(seq,tick,BoundaryReason::Filtered);break;
    case 4: ++r.truncations; impl->cut(seq,tick,BoundaryReason::Truncated);break;
    case 6: ++r.clockLosses; impl->cut(seq,tick,BoundaryReason::ClockLoss);break;
    default: ++r.gaps; impl->cut(seq,tick,BoundaryReason::CaptureGap);break;
    }
}
void Analyzer::finish(){
    impl->ep0.drain(Request::Outcome::Incomplete);
    for(auto &t:impl->tracks)t.finish(impl->report.streams[t.index]);
    impl->tracks.clear();
    impl->report.survey=impl->survey.finish(impl->report.hz);
}
Snapshot Analyzer::snapshot()const{
    auto snapshot=std::make_shared<Report>(impl->report);
    snapshot->timeline=impl->timeline.snapshot();
    const auto &breaks=snapshot->timeline.breaks;
    // Window summaries arrive after individual packet events within that window.
    auto earlier=[](const Event &a,const Event &b){return a.tick<b.tick;};
    for(auto &s:snapshot->streams){
        // Relabel the immutable view only. A later BUS close may explain
        // an earlier break without replaying packets or double-cutting.
        for(int i=0;i<s.events.size();++i){
            const auto &e=s.events.at(i);
            if(e.code!="SOF_GAP")continue;
            const auto it=std::lower_bound(breaks.cbegin(),breaks.cend(),e.seq,
                [](const SofBreak &b,u64 seq){return b.seq<seq;});
            if(it==breaks.cend() || it->seq!=e.seq)continue;
            auto &row=s.events[i];
            row.code=it->reason();
            row.deltaMs=double(it->last-it->first)*1000/snapshot->hz;
            row.note=it->evidence?"与总线事件重叠，重新同步":"SOF 不连续，原因未定";
            if(it->has(BusInterval::Blind))row.note+=" · 高速接收盲区";
        }
        if(!std::is_sorted(s.events.cbegin(),s.events.cend(),earlier))
            std::stable_sort(s.events.begin(),s.events.end(),earlier);
    }
    return snapshot;
}
}
