#pragma once
#include "session.h"
#include "transport/backend.h"
#include "iso/iso.h"
#include "traffic.h"

namespace uba {
struct RunAnalysis {
    std::shared_ptr<iso::Analyzer> streams;
    std::shared_ptr<Traffic> traffic;
    Sinks sinks;
};
struct Services {
    TransportBackend backend;
    using Factory=std::function<std::shared_ptr<PacketSink>()>;
    QVector<Factory> analyzers;
    RunAnalysis createAnalysis(const QVector<iso::Format> &preset) const;
};
// Keep a replacement run isolated from the displayed session until all
// analyzers have published their final snapshots. Replay emits page zero only.
class StreamReplay {
public:
    StreamReplay(const Services &,const QString &archive,const QVector<iso::Format> &,QString source);
    bool take(Update &out);
    RunAnalysis run;
    std::shared_ptr<Session> session;
    QString source;
    QJsonArray config;
private:
    QVector<Packet> rows;
};
Services desktopServices();
}
