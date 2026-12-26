#pragma once
#include "analysis.h"
#include <vector>

namespace uba {
// Replay is synchronous. During capture each analyzer has an independent
// bounded queue of immutable, implicitly shared blocks. Never stall the reader.
class AnalysisWorker {
public:
    explicit AnalysisWorker(Sinks sinks,bool live);
    ~AnalysisWorker();
    void submit(const QVector<Packet> &,const QVector<Boundary> &,u64 hz,bool snapshot);
    void finish(bool complete);
    QStringList errors() const;
    int highWater() const;
    static constexpr int Capacity=32;
private:
    struct Lane;
    std::vector<std::unique_ptr<Lane>> lanes;
    Analysis replay;
    bool finished=false,submitted=false;
};
}
