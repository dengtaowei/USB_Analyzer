#pragma once
#include "../rowindex.h"
#include "audiostate.h"
#include <QJsonArray>
#include <QJsonObject>
#include <cmath>

namespace uba::iso {
struct Format;
struct Stream;

// One service may consist of up to three transactions. Byte boundaries can
// split an interleaved sample frame. Keep the original DATA offsets.
struct Part {u64 token=0,data=0,tick=0;int bytes=0;};
struct Chunk {
    u64 first=0,last=0,tick=0,span=0,sof=0,frame=0,segment=0;
    int count=0;
    Part parts[3];
    QByteArray pcm;
};
QDataStream &operator<<(QDataStream &,const Chunk &);
QDataStream &operator>>(QDataStream &,Chunk &);
struct Gap {
    u64 first=0,last=0,tick=0,span=0,frame=0,sof=0;
    QString reason;
    QJsonObject json(u64 hz)const;
};
QDataStream &operator<<(QDataStream &,const Gap &);
QDataStream &operator>>(QDataStream &,Gap &);

struct Level {
    double minimum=0,maximum=0,sum=0,squares=0;
    u64 clips=0,count=0;
    void add(double sample,double scale);
    void merge(const Level &);
    double peak()const{return qMax(qAbs(minimum),qAbs(maximum));}
    double rms()const{return count?std::sqrt(squares/count):0;}
    double dc()const{return count?sum/count:0;}
    QJsonObject json(double scale)const;
};
struct Bin {
    u64 begin=0,end=0,tick=0,until=0,segment=0;
    bool mixed=false;
    QVector<Level> levels;
    void merge(const Bin &);
};
struct Slice {
    QVector<Bin> bins;
    Bin total;
    QVector<Gap> marks;
};
struct Hit {
    u64 token=0,data=0,sof=0,begin=0,end=0,tick=0;
    QJsonObject json()const;
};
struct RateSpan {
    u64 first=0,last=0,cycles=0,frames=0,ticks=0,measured=0,intervals=0;
    void service(u64 token,u64 data,int samples);
    QJsonObject json(const Format &,u64 hz)const;
};

struct PcmIndex {
    static constexpr int blockSize=128;
    RowIndex<Chunk,blockSize> chunks;
    RowIndex<Gap> gaps;
    QVector<u64> starts,ticks;
    QVector<Bin> overview;
    Bin total;
    int group=1,accumulated=0;
    u64 frames=0;
    void append(const Format &,Chunk);
    QMap<QString,Gap> firstByReason;
    void gap(Gap g){
        g.frame=frames;
        if(!firstByReason.contains(g.reason))firstByReason.insert(g.reason,g);
        gaps.append(g);
    }
    int blockFor(u64 frame)const;
    // Returns frames (one past the last sample) when no PCM covers this tick.
    struct BlockCache { int index=-1; QVector<Chunk> rows; };
    u64 frameAtTick(u64 tick,BlockCache &cache)const;
    Hit locate(const Format &,u64 n,bool byPacket=false)const;
    Bin measure(const Format &,const Chunk &,int from,int to)const;
};
struct AudioTiming {
    u64 captureBreaks=0,unanchoredFrames=0,unanchoredServices=0;
    u64 leading=0,checksumErrors=0,captureGaps=0,segments=0;
    u64 activation=0,activationTick=0,firstTokenTick=0,firstData=0,firstDataTick=0,firstPcm=0,firstPcmTick=0;
    RateSpan full,active;
};
struct Audio {
    PcmIndex pcm;
    AudioTiming timing;
    AudioControlState controls;
    QString error;
    QJsonObject summary(const Format &,u64 hz)const;
};
double scale(const Format &);
qint64 sample(const char *,const Format &);
QJsonArray levelsJson(const Bin &,const Format &);
QString formatError(const Format &);

}
