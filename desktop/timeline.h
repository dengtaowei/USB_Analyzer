#pragma once
#include "protocol.h"
#include <algorithm>
#include <deque>

namespace uba {
// Physical observations can lead or trail their DMA packets. Only the SOF
// samples themselves are ordered. Join closed, half-open intervals by tick.
struct SofBreak {
    u64 first,last,seq,previousSeq;
    unsigned evidence=0;
    bool has(int kind)const{return evidence & (1u<<kind);}
    QString reason()const{
        if(has(BusInterval::Reset))return "RESET_CANDIDATE";
        if(has(BusInterval::Suspend) && has(BusInterval::Resume))return "SUSPEND_RESUME";
        if(has(BusInterval::Suspend))return "SUSPEND";
        if(has(BusInterval::Resume))return "RESUME";
        if(has(BusInterval::Blind))return "HS_BLIND";
        return "SOF_GAP";
    }
};
struct TimelineSnapshot {
    QVector<SofBreak> breaks;
    u64 omitted=0,unmatchedIntervals=0;
    int correlated=0;
};

class BusTimeline {
    static constexpr int limit=4096;
    std::deque<SofBreak> breaks;
    std::deque<BusInterval> ahead;
    u64 omitted=0,overflow=0,previous=0,previousSeq=0;
    int speed=0,frame=-1,phase=-1;
    static void join(SofBreak &gap,const BusInterval &r){
        if(r.first<gap.last && gap.first<r.last && r.first<r.last && gap.first<gap.last)
            gap.evidence|=1u<<r.kind;
    }
public:
    void observe(const BusInterval &r){
        auto i=std::upper_bound(breaks.begin(),breaks.end(),r.first,
            [](u64 tick,const SofBreak &g){return tick<g.last;});
        for(;i!=breaks.end() && i->first<r.last;++i)join(*i,r);
        if(r.last>previous){
            if(ahead.size()==limit){ahead.pop_front();++overflow;}
            ahead.push_back(r);
        }
    }
    // A real capture discontinuity or filtering boundary ends a SOF chain.
    // Neither changes an independent sideband interval.
    void boundary(){frame=-1;phase=-1;}
    int micro()const{return phase;}
    // Accept validated SOFs only. Return false on a cadence or frame jump.
    bool sof(const Packet &p,u64 hz){
        const bool hs=p.speed==2;
        bool ok=true;
        if(frame>=0){
            const int jump=(p.frame-frame+2048)%2048;
            const bool expected=hs?(phase<0?jump<=1:jump==(phase==7?1:0)):jump==1;
            const double dt=double(p.tick-previous)*(hs?8000:1000)/hz;
            ok=speed==p.speed && expected && dt>=0.75 && dt<=1.25;
            if(!ok){
                SofBreak gap{previous,p.tick,p.seq,previousSeq};
                for(const auto &r:ahead)join(gap,r);
                if(breaks.size()==limit){breaks.pop_front();++omitted;}
                breaks.push_back(gap);
                phase=-1;
            }else if(hs && jump==1)phase=0;
            else if(hs && phase>=0)++phase;
        }
        if(!hs)phase=0;
        previous=p.tick;previousSeq=p.seq;speed=p.speed;frame=p.frame;
        // Close order can differ from start order during HS probes.
        while(!ahead.empty() && ahead.front().last<=previous)ahead.pop_front();
        return ok;
    }
    TimelineSnapshot snapshot()const{
        TimelineSnapshot out;
        out.omitted=omitted;out.unmatchedIntervals=overflow;
        out.breaks.reserve(int(breaks.size()));
        for(const auto &g:breaks){
            out.breaks.append(g);
            if(g.evidence)++out.correlated;
        }
        return out;
    }
};
}
