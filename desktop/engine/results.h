#pragma once
#include "query.h"

namespace uba::engine {
// Source facts belong to the producer of a measurement. Packet numbers are
// inclusive. A negative segment means that continuity is unknown.
struct SampleOrigin {
    u64 first=0,last=0,tick=UINT64_MAX;
    int segment=-1;
    bool valid=true,breakBefore=false,partial=false;
};
struct Page {
    int skip,limit;
    Array rows;
    u64 count=0;
    explicit Page(Json);
    bool wanted(){return count++>=u64(skip) && rows.size()<limit;}
    void add(Json values,SampleOrigin origin={});
    Json json()const;
};
namespace results {
struct Sample {
    QString archive;
    SampleOrigin origin;
    Json values;
    QJsonValue field(QString name)const;
};
struct Series {
    QVector<Sample> samples;
    QStringList warnings;
    QString alignment;
};
Json measured(Json values,SampleOrigin origin);
void save(QString id,Json full);
Json forClient(Json full,Json params);
Json forClient(Json job);
Json summary(Json full);
bool interrupted(const Json &info);
Series select(const Json &job,QString source,int inputIndex,Json bounds,const Json &archives);
}
}
