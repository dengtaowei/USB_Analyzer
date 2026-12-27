#pragma once
#include "protocol.h"
#include "analysisworker.h"
#include "hardware.h"
#include "transport.h"
#include <functional>
#include <atomic>
#include <mutex>
#include <thread>

namespace uba {
struct Bookmark {qint64 offset; Decoder state; u64 trailingNak=0;};
struct Job {
    QString path;
    int ms=0; // 0 = replay
    CapturePolicy policy{};
};
struct Update {
    u64 trailingNak=0;
    QVector<Packet> rows;
    Stats stats;
    int page=0, percent=0, analysisPeak=0;
    bool finished=false,stopped=false;
    QString error;
    QStringList analysisWarnings;
};
class Session {
public:
    using StreamFactory=std::function<std::unique_ptr<Stream>()>;
    explicit Session(Job job,Sinks sinks={},StreamFactory open={});
    ~Session();
    std::atomic<bool> stop{false};
    std::atomic<bool> receiving{false}; // first successful PS response, including heartbeat
    bool take(Update &out);
    int pages() const { return marks.size(); }  // after final update
    int pageFor(u64 seq) const;
    QVector<Packet> readPage(int i,QVector<Boundary> *markers=nullptr) const;
    u64 trailingNak(int page) const{return marks.at(page).trailingNak;}
    const Job job;
private:
    void work();
    std::mutex guard;
    Update pending;
    bool ready=false;
    QVector<Bookmark> marks;
    Stats finalStats;
    AnalysisWorker observers;
    StreamFactory openLink;
    std::thread worker;
};
}
