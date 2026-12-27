#include "track.h"
#include <QtEndian>
#include <algorithm>

namespace uba::iso {
void Track::event(Stream &s,const Stamp &a,QString code,double amount,QString note,
                  bool warning,double delta,u64 end){
    if(warning && !s.firstWarning)s.firstWarning=a.seq;
    // Keep first evidence, reserve space for anomalies after long runs.
    if(s.events.size()>=(warning?4096:3072)){s.omitted++;return;}
    s.events.append(Event{code,a.seq,a.tick,end,a.sof,a.frame,a.micro,amount,delta,note,warning});
}
void Track::point(Stream &s,Point p){
    if(s.points.size()>=8192){
        s.points.remove(0,1024);
        s.omittedPoints+=1024;
    }
    s.points.append(p);
}
void Track::cut(Stream &s,const Stamp &a,QString reason){
    if(video.start.seq)endFrame(s,a,false);
    if(s.fmt.kind==Kind::Audio)flushAudio(s);
    batch={};prev={};window={};lastFid=-1;firstVideo=true;
    windowUnits=windowCount=0;previousAudio={};
    trusted=false;
    s.uncertain++;
    event(s,a,reason,0,"连续性未知，重新同步");
    point(s,{a.seq,a.tick,0,0,false});
}
void Track::finish(Stream &s){
    if(batch.tokens){
        if(batch.tokens==batch.packets || batch.invalid)service(s);
        else {auto at=batch.at;cut(s,at,"CAPTURE_EDGE");}
    }
    if(video.start.seq)endFrame(s,video.start,false);
    if(s.fmt.kind==Kind::Audio)flushAudio(s);
}

static bool validPids(const Service &b,bool in){
    static const int data[]={Data0,Data1,Data2};
    if(!b.packets || b.packets>3)return false;
    for(int i=0;i<b.packets;i++){
        int expected=in?data[b.packets-i-1]:(i==b.packets-1?data[i]:Mdata);
        if(b.ids[i]!=expected)return false;
    }
    return true;
}
void Track::service(Stream &s){
    Service b=std::move(batch);batch={};
    auto &a=b.at;
    if(!s.first)s.first=a.seq;
    s.last=a.seq;s.services++;
    if(prev.seq){
        const u64 distance=a.slot-prev.slot;
        int period=s.fmt.period();
        if(distance!=u64(period)){
            double ms=(a.tick-prev.tick)*1000./hz;
            if(distance>u64(period) && distance%period==0){
                u64 n=distance/period-1;
                s.missing+=n;
                event(s,a,"NO_TOKEN",n,"前一服务 #"+QString::number(prev.seq),true,ms);
            }else event(s,a,"CADENCE",distance,{},true,ms);
            cut(s,a,"RESYNC");
        }
    }
    prev=a;
    if(b.invalid || b.tokens!=b.packets || !validPids(b,s.fmt.in())){
        if(!b.invalid && b.packets<b.tokens){
            s.noData+=b.tokens-b.packets;
            event(s,a,s.fmt.in()?"NO_RESPONSE":"NO_OUT_DATA",b.tokens-b.packets);
        }else{
            s.invalid++;
            event(s,a,b.invalid?"INVALID_DATA":"PID_SEQUENCE",b.packets);
        }
        cut(s,a,"RESYNC");return;
    }
    if(b.payload.isEmpty()){
        bool startup=trusted && !started;
        if(startup)s.startZlp++;else if(trusted)s.runZlp++;
        if(s.fmt.kind!=Kind::Video)
            event(s,a,!trusted?"ZLP_UNKNOWN":startup?"ZLP_START":"ZLP_RUN",0,{},!startup,0,b.end);
    }else{
        started=true;trusted=true;
    }
    switch(s.fmt.kind){
    case Kind::Video: if(!b.payload.isEmpty())uvc(s,b);break;
    case Kind::Audio: audio(s,b);break;
    case Kind::Feedback:{
        int n=b.logical;
        if(n==3 || n==4){
            auto p=reinterpret_cast<const uchar*>(b.payload.constData());
            s.feedbackRaw=n==3?(u32(p[0])|(u32(p[1])<<8)|(u32(p[2])<<16)):qFromLittleEndian<u32>(p);
            s.feedbackHz=s.feedbackRaw*double(s.fmt.quantum())/(n==3?16384.:65536.);
            if(s.services==1 || !window.seq || a.tick-window.tick>=hz){
                event(s,a,"FEEDBACK",s.feedbackHz,"0x"+hex(s.feedbackRaw,n*2),false);
                point(s,{a.seq,a.tick,s.feedbackHz});window=a;
            }
        }else if(n)event(s,a,"FEEDBACK_SIZE",n);
        break;
    }
    case Kind::Generic: if(s.services==1)event(s,a,"SERVICE",b.logical,{},false);break;
    }
}

void Track::flushAudio(Stream &s){
    if(!windowCount)return;
    double rate=double(windowUnits)*s.fmt.quantum()/(windowCount*s.fmt.period());
    double jitter=windowCount>1?windowJitterUs/1000.:-1.;
    point(s,{window.seq,window.tick,rate,jitter,true,double(windowUnits)});
    bool partial=windowCount*s.fmt.period()<u64(s.fmt.quantum());
    if(periods)periods->append({window.seq,windowEnd,window.tick,qMax(previousAudio.tick,window.tick)-window.tick,
        s.fmt.addr,s.fmt.endpoint,partial?"AUDIO_PARTIAL":"AUDIO_WINDOW",rate});
    event(s,window,partial?"AUDIO_PARTIAL":"AUDIO_WINDOW",rate,
          QString("%1 周期 · %2 采样帧 · ").arg(windowCount).arg(windowUnits)+
          (windowCount>1?QString("最大偏差 %1 μs").arg(windowJitterUs,0,'f',2):"间隔不足"),false,0,windowEnd);
    window={};windowCount=windowUnits=0;windowJitterUs=0;
}
void Track::audio(Stream &s,const Service &b){
    const auto &a=b.at;
    const int n=b.logical,stride=s.fmt.slot*s.fmt.channels;
    if(!s.fmt.pcm || !stride)return;
    if(n%stride){
        s.misaligned++;
        event(s,a,"PCM_ALIGNMENT",n,QString("采样帧 %1 B").arg(stride));
        cut(s,a,"RESYNC");return;
    }
    int count=n/stride;
    if(n && !b.sliced && std::all_of(b.payload.cbegin(),b.payload.cend(),[](char c){return !c;})){
        if(!s.allZero)event(s,a,"PCM_ZERO",count,{},false);
        s.allZero++;
    }
    if(n && s.fmt.rate){
        double nominal=double(s.fmt.rate)*s.fmt.period()/s.fmt.quantum();
        // Asynchronous clocks and fractional rates legitimately use varying lengths.
        if(qAbs(nominal-count)>1.01)event(s,a,"PCM_SIZE",count,QString("标称 %1").arg(nominal,0,'f',3));
        else if(nominal==int(nominal) && count!=int(nominal))
            event(s,a,"PCM_VARIATION",count,QString("标称 %1 · 载荷 %2 B").arg(nominal).arg(n),false,0,b.end);
    }
    if(previousAudio.seq){
        const double period=double(s.fmt.period())/s.fmt.quantum();
        windowJitterUs=qMax(windowJitterUs,1e6*qAbs(double(a.tick-previousAudio.tick)/hz-period));
        s.rateTicks+=a.tick-previousAudio.tick;
        s.busTicks+=a.slot-previousAudio.slot;
        s.rateUnits+=previousSamples;
    }
    if(window.seq && a.slot-window.slot>=u64(s.fmt.quantum()))flushAudio(s);
    previousAudio=a;previousSamples=count;
    if(!window.seq)window=a;
    s.samples+=count;windowUnits+=count;windowCount++;windowEnd=b.end;
}

void Track::endFrame(Stream &s,const Stamp &at,bool eof,u64 end){
    if(!video.start.seq)return;
    if(!end)end=at.seq;
    auto &f=video;
    QString note=QString("FID %1").arg(f.fid);
    if(f.hasPts)note+="   PTS "+QString::number(f.pts);
    if(f.hasScr)note+=QString("   SCR %1 / %2").arg(f.scr).arg(f.sof);
    bool jpeg=s.fmt.encoding=="MJPEG";
    const int before=s.events.size();
    QString frameCode;
    bool broken=jpeg && (f.prefix!=QByteArray::fromHex("ffd8") || !f.tail.contains(QByteArray::fromHex("ffd9")));
    if(s.fmt.encoding=="YUY2" && s.fmt.width && s.fmt.height)
        broken=f.bytes!=u64(s.fmt.width)*s.fmt.height*2;
    if(!eof || !f.bytes || (firstVideo && broken) || (jpeg && broken && f.sliced && !f.error)){
        s.partial++;
        frameCode="FRAME_PARTIAL";
        event(s,f.start,"FRAME_PARTIAL",f.bytes,note,true,0,end);
        window={};
    }else if(f.error || broken){
        s.damaged++;
        frameCode="FRAME_ERROR";
        event(s,f.start,"FRAME_ERROR",f.bytes,note,true,0,end);
        window={};
    }else{
        s.frames++;
        double ms=0;
        if(window.seq && at.tick>window.tick){
            u64 dt=at.tick-window.tick;
            s.rateUnits++;s.rateTicks+=dt;s.busTicks+=at.slot-window.slot;
            ms=1000.*dt/hz;s.maxIntervalMs=qMax(s.maxIntervalMs,ms);
            point(s,{f.start.seq,at.tick,double(hz)/dt,ms,true,double(f.bytes)});
            s.eofIntervals++;
        }
        bool slow=s.fmt.frame100ns && ms>s.fmt.frame100ns*0.00015;
        if(slow)s.slow++;
        frameCode=slow?"FRAME_LONG":"FRAME";
        event(s,f.start,slow?"FRAME_LONG":"FRAME",f.bytes,note,slow,ms,end);
        window=at;
    }
    if(periods)periods->append({f.start.seq,end,f.start.tick,qMax(at.tick,f.start.tick)-f.start.tick,
        s.fmt.addr,s.fmt.endpoint,frameCode,double(f.bytes)});
    if(s.events.size()>before){
        auto &ev=s.events.last();
        ev.fid=f.fid;ev.endTick=at.tick;
        if(f.hasPts)ev.pts=f.pts;
        if(f.hasScr){ev.scr=f.scr;ev.scrSof=f.sof;}
    }
    video={};firstVideo=false;
}

void Track::uvc(Stream &s,const Service &b){
    const auto &a=b.at;
    const uchar *p=reinterpret_cast<const uchar*>(b.payload.constData());
    int n=b.logical,len=p[0],flags=n>=2?p[1]:0;
    if(b.sliced && len>b.payload.size() && len<=n){
        event(s,a,"HEADER_CUT",len);cut(s,a,"RESYNC");return;
    }
    bool pts=flags&4,scr=flags&8;
    if(len<2+4*pts+6*scr || len>n){
        s.invalid++;event(s,a,"UVC_HEADER",len);cut(s,a,"RESYNC");return;
    }
    int id=flags&1;
    if(video.start.seq && id!=video.fid)endFrame(s,a,false);
    if(flags&64){s.deviceErrors++;event(s,a,"UVC_ERR",n);}
    if(n==len)s.headerOnly++;
    if(!video.start.seq && n>len){
        video.start=a;video.fid=id;
        if(lastFid==id)event(s,a,"REPEATED_FID",id);
        lastFid=id;
    }
    if(!video.start.seq)return;
    video.error|=bool(flags&64);
    if(pts && !video.hasPts){
        video.pts=qFromLittleEndian<u32>(p+2);video.hasPts=true;s.pts++;
    }
    if(scr && !video.hasScr){
        const auto *q=p+2+4*pts;
        video.scr=qFromLittleEndian<u32>(q);video.sof=qFromLittleEndian<quint16>(q+4)&2047;
        video.hasScr=true;s.scr++;
    }
    if(n>len){
        if(video.prefix.size()<2 && u64(video.prefix.size())==video.bytes)
            video.prefix+=b.payload.mid(len,2-video.prefix.size());
        video.sliced|=b.sliced;
        video.tail=b.sliced?b.tail:(video.tail+b.payload.right(qMin(16,n-len))).right(16);
        video.bytes+=n-len;
    }
    if(flags&2)endFrame(s,a,true,b.end);
}
}
