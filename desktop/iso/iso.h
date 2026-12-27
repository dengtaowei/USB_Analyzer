#pragma once
#include "../analysis.h"
#include "../timeline.h"
#include "../rowindex.h"
#include <QMap>
#include <QJsonObject>
#include <memory>

namespace uba::iso {
enum class Kind { Generic, Video, Audio, Feedback };
struct Format {
    Kind kind=Kind::Generic;
    int addr=0, endpoint=0, iface=0, alt=0, speed=2, interval=1;
    int maxPacket=0, transactions=1, sync=0, usage=0, version=0;
    int channels=0, slot=0, bits=0, rate=0, terminal=0, clock=0;
    int width=0,height=0;
    u32 frame100ns=0;
    bool manual=false,pcm=false;
    QString encoding;
    bool in() const {return endpoint&128;}
    int key() const {return addr*256+endpoint;}
    int period() const {return 1<<(interval-1);}
    int quantum() const {return speed==2?8000:1000;}
    QString name() const;
};
struct Event {
    QString code;
    u64 seq=0,tick=0,endSeq=0,sof=0;
    int frame=-1,micro=-1;
    double amount=0,deltaMs=0;
    QString note;
    bool warning=false;
    int fid=-1;
    qint64 pts=-1,scr=-1;
    int scrSof=-1;
    u64 endTick=0;
};
struct Point {
    u64 seq=0,tick=0;
    double rate=0,intervalMs=0;
    bool valid=true;
    double size=0;
};
struct Stream {
    Format fmt;
    u64 sliced=0;
    u64 first=0,last=0,services=0,tokens=0,packets=0,bytes=0,missing=0,noData=0,
        invalid=0,uncertain=0,startZlp=0,runZlp=0,allZero=0,samples=0,misaligned=0,
        frames=0,damaged=0,partial=0,headerOnly=0,deviceErrors=0,slow=0;
    u64 pts=0,scr=0,feedbackRaw=0,omitted=0,omittedPoints=0,firstWarning=0;
    u64 rateUnits=0,rateTicks=0,busTicks=0;
    u64 eofIntervals=0;
    double feedbackHz=0,maxIntervalMs=0;
    QMap<int,u64> lengths;
    QVector<Event> events;
    QVector<Point> points;
    double rate(u64 hz)const {return rateTicks?double(rateUnits)*hz/rateTicks:0;}
    double nominalRate()const {return busTicks?double(rateUnits)*fmt.quantum()/busTicks:0;}
    QString title() const;
};
// Full session frame/window index. The separate event list is a bounded preview.
struct Period {
    u64 first=0,last=0,tick=0,span=0;
    int address=0,endpoint=0;
    QString code;
    double amount=0;
};
inline QDataStream &operator<<(QDataStream &s,const Period &v){
    return s<<v.first<<v.last<<v.tick<<v.span<<v.address<<v.endpoint<<v.code<<v.amount;
}
inline QDataStream &operator>>(QDataStream &s,Period &v){
    return s>>v.first>>v.last>>v.tick>>v.span>>v.address>>v.endpoint>>v.code>>v.amount;
}
struct Report {
    RowIndex<Period> periods;
    QVector<Stream> streams;
    TimelineSnapshot timeline;
    u64 gaps=0,clockLosses=0,truncations=0,packetErrors=0,resets=0;
    u64 hz=0,interruptions=0,folds=0,configs=0,omittedStreams=0,sofTicks=0,sofNominalNs=0;
    double sofPpm() const;
    QJsonObject json() const;
};
using Snapshot=std::shared_ptr<const Report>;

class Analyzer final:public PacketSink {
public:
    explicit Analyzer(const QVector<Format> &preset={});
    ~Analyzer();
    void accept(const Packet &,u64 hz) override;
    void boundary(u64 seq,u64 tick,int kind) override;
    void busInterval(const BusInterval &) override;
    void finish() override;
    void checkpoint() override {std::atomic_store(&published,snapshot());}
    void failed() noexcept override {std::atomic_store(&published,Snapshot{});}
    Snapshot latest() const {return std::atomic_load(&published);}
private:
    Snapshot published;
    Snapshot snapshot() const;
    struct Impl;
    std::unique_ptr<Impl> impl;
};
QVector<Format> readProfile(const QString &path);
}
