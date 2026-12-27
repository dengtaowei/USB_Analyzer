#pragma once
#include "protocol.h"
#include <QStringList>
#include <memory>

namespace uba {
// One instance per run. Calls are serialized per sink. Live sinks run on dedicated workers.
// Publish immutable snapshots in checkpoint() for readers on the GUI thread.
struct PacketSink {
    virtual ~PacketSink()=default;
    virtual void accept(const Packet &,u64 hz)=0;
    virtual void boundary(u64 seq,u64 tick,int kind)=0;
    // Late WATCH/NOTE reference a prior packet or timer. No continuity break.
    virtual void metadata(u64 /*seq*/,u64 /*tick*/,const QByteArray & /*body*/){}
    // One typed callback per validated interval. Packet order is independent.
    virtual void polling(const PollSummary &,u64 /*hz*/){}
    virtual void busInterval(const BusInterval &){}
    virtual void finish(){}
    virtual void checkpoint(){}
    virtual void failed() noexcept {} // unpublish incomplete snapshots
};
using Sinks=QVector<std::shared_ptr<PacketSink>>;
// Shared ordered dispatch for live analysis, replay and policy previews.
// This path propagates errors. Analysis isolates failures of optional observers.
void dispatchBatch(PacketSink &sink,const QVector<Packet> &packets,
                   const QVector<Boundary> &markers,u64 hz);
class Analysis {
public:
    explicit Analysis(Sinks observers,int first=1):sinks(std::move(observers)),base(first){}
    void feed(const QVector<Packet> &,const QVector<Boundary> &,u64 hz);
    void checkpoint(bool final=false);
    void discard() noexcept;
    const QStringList &errors() const {return warnings;}
private:
    Sinks sinks;
    int base;
    QStringList warnings;
    template<class F> void deliver(F callback);
};
}
