#pragma once
#include "../services.h"
#include "query.h"
#include <QMutex>
#include <QMutexLocker>
#include <QFileInfo>

namespace uba::engine {
struct Progress {
    std::atomic<bool> cancel{false};
    std::atomic<int> percent{0};
    QMutex lock;
    Json current;
    void check()const{require(!cancel,"任务已取消");}
    void publish(Json j){QMutexLocker guard(&lock); current=j;}
    Json snapshot(){QMutexLocker guard(&lock); return current;}
};
struct PacketLookup {
    int index=-1;
    QVector<Packet> rows;
    Packet get(Session &,u64 seq);
};
void verifyArchive(Json info);
struct Archive {
    QString id;
    std::shared_ptr<Session> session;
    RunAnalysis run;
    Stats stats;
    Json info;
    void verify()const;
    Json query(QString op,Json args,Progress &)const;
};
using Handle=std::shared_ptr<Archive>;
Handle load(QString id,Job,Json options,StreamFactory,Progress &);
Handle restore(Json info,Progress &);
CapturePolicy policy(Json);
Json analyze(const Archive &,Json,Progress &);
}
