#pragma once
#include "query.h"
#include <QElapsedTimer>

namespace uba::engine {
// Owned by the engine thread. Readers and workers receive const or implicitly
// shared snapshots. Only commit() can install a requested durable mutation.
class EngineState {
    struct Records {
        Json sessions,configs,archives,jobs,focus;
        QString active;
    };
    Records current;
    bool manual=false;
    Json connections;
    Array log;
    QString revision;
    bool dirty=false,changed=true;
    QElapsedTimer clock;
    qint64 nextSave=0,lastPublish=0,historyMs=0,historyBytes=0;
    void commit(Records next);
public:
    EngineState();
    const Json &sessions()const{return current.sessions;}
    const Json &archives()const{return current.archives;}
    const Json &jobs()const{return current.jobs;}
    const QString &active()const{return current.active;}
    const Json &focus()const{return current.focus;}
    Json configuration(QString client)const{return current.configs.value(client).toObject();}
    Json metrics()const;
    Json saveSession(Json args);
    Json appendEvidence(QString key,Json evidence);
    Json configure(QString client,QString op,Json args);
    void beginTask(Json job,bool capture);
    void completeTask(Json job,Json archive,Json focus);
    void markCancelled(QString id);

    // Device control must not wait for a successful history checkpoint.
    bool isManual()const{return manual;}
    void setManual(bool enabled);
    QString device(QString client)const{return connections.value(client).toString();}
    void selectDevice(QString client,QString id);
    void attend(Json);
    void record(Json);
    void flush();
    bool needsPublish(bool running)const;
    void publish(Json progress);
};
}
