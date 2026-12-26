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
    int speed=0,pending=-1;
    bool aligned=false;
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
        Stream s;s.fmt=f;
        report.streams.append(s);
        tracks.insert(f.key(),t);
    }
    Stamp stamp(u64 seq,u64 tick) const {
        Stamp a=sof; a.seq=seq;a.tick=tick;a.slot=slot;return a;
    }
    void cut(u64 seq,u64 tick,int kind){
        if(kind==3)report.folds++;else report.interruptions++;
        for(auto &t:tracks){
            auto &s=report.streams[t.index];
            if(t.batch.tokens || t.prev.seq || t.video.start.seq)
                t.cut(s,stamp(seq,tick),kind==3?"FILTERED":kind==2?"RESET":"CAPTURE_GAP");
        }
        ep0.reset(kind==2);
        if(kind==2)tracks.clear();
        pending=-1;sof={};aligned=false;
    }
    void nextSof(const Packet &p){
        const int quantum=p.speed==2?8000:1000;
        if(sof.sof){
            const double dt=double(p.tick-sof.tick)*quantum/report.hz;
            const int jump=(p.frame-sof.frame+2048)%2048;
            const bool hs=p.speed==2;
            bool expected=hs?(aligned?jump==(sof.micro==7?1:0):jump<=1):jump==1;
            if(!expected || speed!=p.speed || dt<0.75 || dt>1.25){
                cut(p.seq,p.tick,1);
            }else{
                report.sofTicks+=p.tick-sof.tick;
                report.sofNominalNs+=1000000000u/quantum;
                if(hs && jump==1)aligned=true;
            }
        }
        for(auto &t:tracks)if(t.batch.tokens)t.service(report.streams[t.index]);
        int micro=p.speed!=2?0:aligned?(sof.micro+1)%8:-1;
        if(sof.frame!=p.frame && aligned)micro=0;
        speed=p.speed;
        sof={p.seq,p.tick,p.seq,++slot,p.frame,micro};
        pending=-1;
    }
    void accept(const Packet &p){
        if(p.pid==Sof){
            if(p.bad() || p.frame<0)cut(p.seq,p.tick,1);
            else nextSof(p);
            return;
        }
        int key=pending;pending=-1;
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
            cut(p.seq,p.tick,1);
        }
    }
};
Analyzer::Analyzer(const QVector<Format> &preset):impl(new Impl(preset)){}
Analyzer::~Analyzer()=default;
void Analyzer::accept(const Packet &p,u64 hz){
    impl->report.hz=hz;
    impl->accept(p);
}
void Analyzer::boundary(u64 seq,u64 tick,int kind){impl->cut(seq,tick,kind);}
void Analyzer::finish(){
    for(auto &t:impl->tracks)t.finish(impl->report.streams[t.index]);
    impl->tracks.clear();
}
Snapshot Analyzer::snapshot()const{
    auto snapshot=std::make_shared<Report>(impl->report);
    // Window summaries arrive after individual packet events within that window.
    auto earlier=[](const Event &a,const Event &b){return a.tick<b.tick;};
    for(auto &s:snapshot->streams){
        if(!std::is_sorted(s.events.cbegin(),s.events.cend(),earlier))
            std::stable_sort(s.events.begin(),s.events.end(),earlier);
    }
    return snapshot;
}
}
