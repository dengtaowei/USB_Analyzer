#include "control.h"
#include "track.h"
#include <algorithm>

namespace uba::iso {
struct Analyzer::Impl {
    Report report;
    Control ep0;
    QMap<int,Track> tracks;
    Stamp sof;
    u64 slot=0;
    int pending=-1;
    BusTimeline timeline;
    explicit Impl(const QVector<Format> &preset){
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
        ep0.frequency=[this](int addr,int ep,int clock,int rate){
            for(auto &t:tracks){
                auto &f=report.streams[t.index].fmt;
                if(f.addr==addr && f.kind==Kind::Audio && !f.manual &&
                   (clock?f.version==2 && f.clock==clock:f.endpoint==ep && f.version==1))f.rate=rate;
            }
        };
        for(auto &f:preset)open(f);
    }
    void open(const Format &f){
        if(tracks.contains(f.key()))return;
        if(report.streams.size()>=128){report.omittedStreams++;return;}
        Track t;t.index=report.streams.size();t.hz=report.hz;t.trusted=!f.manual;
        t.periods=&report.periods;
        Stream s;s.fmt=f;
        report.streams.append(s);
        tracks.insert(f.key(),t);
    }
    Stamp stamp(u64 seq,u64 tick) const {
        Stamp a=sof; a.seq=seq;a.tick=tick;a.slot=slot;return a;
    }
    void cut(u64 seq,u64 tick,const QString &reason,int nextFrame=-1){
        if(reason=="FILTERED")report.folds++;else report.interruptions++;
        const bool reset=reason=="RESET";
        const bool cadence=reason=="SOF_GAP";
        Stamp edge=stamp(seq,tick);
        if(cadence){
            // Locate opens the returning SOF. Its frame belongs to the new
            // chain. HS microframe phase is unknown until the next rollover.
            edge.sof=seq;edge.frame=nextFrame;edge.micro=timeline.micro();
        }else timeline.boundary();
        for(auto &t:tracks){
            auto &s=report.streams[t.index];
            if(!t.batch.tokens && !t.prev.seq && !t.video.start.seq)continue;
            // Keep a completed last service before sleep. Never infer a
            // missing response when a gap cuts through a transaction.
            if(cadence && t.batch.tokens && t.batch.tokens==t.batch.packets)t.service(s);
            t.cut(s,edge,reason);
        }
        ep0.reset(reset);
        if(reset)tracks.clear();
        pending=-1;sof={};
    }
    void nextSof(const Packet &p){
        if(!timeline.sof(p,report.hz)){
            cut(p.seq,p.tick,"SOF_GAP",p.frame);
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
        cut(p.seq,p.tick,"PACKET_ERROR");
    }
    void accept(const Packet &p){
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
            if(!sof.sof || s.fmt.speed!=p.speed){
                if(!s.uncertain)t.cut(s,stamp(p.seq,p.tick),"NO_SOF");
                return;
            }
            t.hz=report.hz;
            auto &b=t.batch;
            if(!b.tokens)b.at=stamp(p.seq,p.tick);
            b.tokens++;s.tokens++;pending=key;
            return;
        }
        if(key>=0 && tracks.contains(key)){
            auto &t=tracks[key];
            auto &s=report.streams[t.index];
            auto &b=t.batch;
            if(!p.data() || p.bad() || p.ep<0 || p.tokenSeq+1!=p.seq){
                if(p.bad() || p.data() || p.handshake()){
                    b.invalid=true;
                    t.event(s,stamp(p.seq,p.tick),p.bad()?"PACKET_ERROR":"UNEXPECTED",0,p.status());
                }
                return;
            }
            int n=p.payloadSize();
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
        }else if(p.bad() && p.ep<0){
            // Corrupt tokens cannot safely be attributed to an endpoint.
            invalid(p);
        }
    }
};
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
    case 2: ++r.resets; impl->cut(seq,tick,"RESET");break;
    case 3: impl->cut(seq,tick,"FILTERED");break;
    case 4: ++r.truncations; impl->cut(seq,tick,"TRUNCATED");break;
    case 6: ++r.clockLosses; impl->cut(seq,tick,"CLOCK_LOSS");break;
    default: ++r.gaps; impl->cut(seq,tick,"CAPTURE_GAP");break;
    }
}
void Analyzer::finish(){
    for(auto &t:impl->tracks)t.finish(impl->report.streams[t.index]);
    impl->tracks.clear();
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
