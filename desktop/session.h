#pragma once
#include "protocol.h"
#include <atomic>
#include <mutex>
#include <thread>

namespace uba {
struct Bookmark {qint64 offset; Decoder state;};
struct Job {
    QString path;
    int ms=0; // 0 = replay
    bool idle=false;
};
struct Update {
    QVector<Packet> rows;
    Stats stats;
    int page=0, percent=0;
    bool finished=false,stopped=false;
    QString error;
};
class Session {
public:
    explicit Session(Job job);
    ~Session();
    std::atomic<bool> stop{false};
    std::atomic<bool> receiving{false}; // first successful PS response, including heartbeat
    bool take(Update &out);
    int pages() const { return marks.size(); }  // after final update
    QVector<Packet> readPage(int i) const;
    const Job job;
private:
    void work();
    std::mutex guard;
    Update pending;
    bool ready=false;
    QVector<Bookmark> marks;
    std::thread worker;
};
}
