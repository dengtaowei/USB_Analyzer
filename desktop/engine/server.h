#pragma once
#include "state.h"
#include "archive.h"
#include "receipts.h"
#include <QFuture>
#include <QThreadPool>

namespace uba::engine {
struct Result {
    Json data;
    Handle handle;
    QString error;
};
struct Task {
    std::shared_ptr<Progress> progress;
    QFuture<Result> future;
    QString reply;
    bool capture=false,evidence=false,chart=false;
};
class Server {
    EngineState state;
    Receipts receipts;
    QElapsedTimer clock;
    qint64 lastPollMs=0;
    QHash<QString,Task> pending;
    QHash<QString,Handle> cache;
    QStringList recent;
    QThreadPool workers,acquisition;
    Json dispatch(QString op,Json a,QString client,QString reply);
    Json start(QString op,Json a,QString client,QString reply);
    void finish(QString id,Task &);
    Json status(QString id)const;
    Json control(QString op,QString id,QString client);
    void publish();
    void request(QString);
public:
    Server();
    void poll();
};
}
