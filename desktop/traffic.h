#pragma once
#include "control/detail.h"
#include "analysis.h"
#include <QJsonObject>
#include "rowindex.h"
#include "descriptors.h"

namespace uba {
enum class EventKind : quint8 {
    Unknown, Endpoint, Control, Scsi, Data, Partial, Unconfirmed, Retry, Toggle,
    ReceiveError, Stall, Gap, Bus, Transaction, NakRun, Packet, Audio, Video, Poll
};
struct Observation {
    u64 first=0,last=0,bytes=0;
    int address=-1,endpoint=-1;
    EventKind kind=EventKind::Unknown;
    QString summary;
    QString label()const;
    bool abnormal()const;
    u64 owner=0; // first packet key of a reassembled transfer, zero for diagnostics
    u64 tick=UINT64_MAX,span=0,naks=0;
    QString code={},result={};
    bool timed()const{return tick!=UINT64_MAX;}
    QJsonObject json(u64 hz)const;
};
QDataStream &operator<<(QDataStream &,const Observation &);
QDataStream &operator>>(QDataStream &,Observation &);
struct Transaction {
    u64 first=0,last=0,owner=0,tick=0;
    quint32 span=0;
    quint16 bytes=0;
    quint8 addr=0,endpoint=0,token=0,data=Invalid,reply=Invalid,flags=0;
    enum { Inferred=1, Iso=2, Broken=4, Sliced=8, Unknown=16, Barrier=32 };
    Observation row(u64 hz)const;
};
QDataStream &operator<<(QDataStream &,const Transaction &);
QDataStream &operator>>(QDataStream &,Transaction &);
struct TrafficReport {
    u64 summarizedNak=0,attempts=0,accepted=0,bytes=0,naks=0,stalls=0,nyets=0,controls=0,iso=0;
    u64 inferred=0,unknown=0,unresolved=0,retries=0,duplicates=0,errors=0,gaps=0;
    u64 failedControls=0,truncated=0,commands=0,failedCommands=0,hz=0;
    RowIndex<Observation> events,bus;
    u64 firstTick=UINT64_MAX,lastTick=0,busEnd=0;
    RowIndex<Transaction> transactions;
    RowIndex<control::Record,128> controlIndex;
    u64 generation=0;
    RowIndex<DeviceDescriptors,16> history;
    QVector<DeviceDescriptors> devices;
    QVector<Observation> endpoints;
    void record(Observation row);
    QJsonObject json(u64 page=0,int limit=256) const;
    qint64 transactionAt(u64 seq)const;
    qint64 transferAt(u64 owner)const;
};
using TrafficSnapshot=std::shared_ptr<const TrafficReport>;
class Traffic final : public PacketSink {
    struct Impl;
    std::unique_ptr<Impl> state;
    TrafficSnapshot published;
public:
    Traffic();
    ~Traffic();
    void accept(const Packet &,u64) override;
    void boundary(u64,u64,int) override;
    void polling(const PollSummary &,u64) override;
    void busInterval(const BusInterval &) override;
    void finish() override;
    void checkpoint() override;
    void failed() noexcept override;
    TrafficSnapshot latest() const{return std::atomic_load(&published);}
};
}
