#pragma once
#include "iso.h"

namespace uba::iso {
enum class BoundaryReason { CaptureGap, ClockLoss, Reset, Filtered, Truncated, SofGap, PacketError, NoSof, CaptureEdge, Resync };
struct Stamp {
    u64 seq=0,tick=0,sof=0,slot=0;
    int frame=-1,micro=-1;
};
struct Service {
    Stamp at;
    int tokens=0,packets=0;
    u64 end=0;
    int ids[3]={};
    Part parts[3];
    QByteArray payload;
    QByteArray tail;
    int logical=0;
    bool sliced=false;
    bool invalid=false,checksum=false;
};
struct Track {
    RowIndex<Period> *periods=nullptr;
    int index=0;
    u64 hz=0;
    bool trusted=true,started=false,firstVideo=true;
    Service batch;
    Stamp prev,window,previousAudio;
    u64 windowUnits=0,windowCount=0,previousSamples=0,windowEnd=0;
    u64 windowZlp=0;
    bool validPcm=false,previousComplete=false,inCaptureGap=false;
    bool hasService=false;
    double windowJitterUs=0;
    int lastFid=-1;
    struct Frame {
        Stamp start;
        int fid=-1;
        u64 bytes=0;
        bool error=false,hasPts=false,hasScr=false;
        u32 pts=0,scr=0;
        int sof=0;
        QByteArray prefix,tail;
        bool sliced=false;
    } video;
    void event(Stream &s,const Stamp &at,QString code,double amount=0,QString note={},
               bool warning=true,double delta=0,u64 end=0);
    void service(Stream &s);
    void boundary(Stream &s,const Stamp &at,BoundaryReason reason);
    void finish(Stream &s);
private:
    void cut(Stream &s,const Stamp &at,BoundaryReason reason);
    void audio(Stream &s,const Service &b);
    void uvc(Stream &s,const Service &b);
    void endFrame(Stream &s,const Stamp &at,bool eof,u64 end=0);
    void point(Stream &s,Point p);
    void timing(Stream &s,const Service &b,int count,bool usable);
    void flushAudio(Stream &s);
};
}
