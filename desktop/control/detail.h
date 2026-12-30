#pragma once
#include "context.h"
#include <QDataStream>
#include <optional>

namespace uba {struct TrafficReport;}
namespace uba::control {
// Immutable facts at completion, before later configuration changes. Payloads
// remain in the archive. Only keep a small preview for short readbacks.
struct Record {
    u64 first=0,last=0,seq=0,tick=0,span=0,identity=0,generation=0;
    int address=0;
    Fields fields;
    QString status;
    int confirmed=0;
    QByteArray preview;
    Diagnosis diagnosis;
    QJsonObject json(u64 hz)const;
};
QDataStream &operator<<(QDataStream &,const Record &);
QDataStream &operator>>(QDataStream &,Record &);
enum Stage { SetupStage,DataStage,StatusStage };
struct Run {
    Stage stage;
    int token,data,bytes,reply;
    u64 first,last,count;
};
struct Detail {
    Record row;
    u64 hz=0,attempted=0,naks=0,pingNaks=0,outNaks=0,retries=0,omitted=0;
    int lastStage=-1,lastReply=Invalid;
    u64 lastResponse=0;
    u64 dataStart=0,dataEnd=0,firstResponse=0,longestNakRun=0;
    u64 firstPing=0,lastPing=0,pings=0;
    QVector<Run> runs;
    std::optional<Record> next,success;
    bool interrupted=false;
    QJsonObject json()const;
};
std::optional<Record> lookup(const TrafficReport &,u64 packet);
Detail detail(const TrafficReport &,u64 packet);
QVector<u64> matches(const TrafficReport &,const Pattern &);
}
