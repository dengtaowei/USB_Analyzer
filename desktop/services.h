#pragma once
#include "session.h"
#include "iso/iso.h"
#include "traffic.h"

namespace uba {
struct TransportBackend {
    QString label;
    std::function<int()> count;
    Session::StreamFactory open;
};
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
Services desktopServices();
}
