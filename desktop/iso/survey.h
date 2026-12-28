#pragma once
#include "../protocol.h"
#include <QJsonArray>
#include <QMap>

namespace uba::iso {
// Observations include non-isochronous traffic. Only the user or enumeration
// can decide what an endpoint carries.
struct Candidate {
    int address=0,endpoint=0,speed=0;
    QMap<int,u64> lengths;
    u64 packets=0;
    double periodUs=0;
    int interval=0,transactions=0;
    int maxPacket() const {return lengths.isEmpty()?0:lengths.lastKey();}
};
struct SurveyResult {
    QMap<int,int> addresses; // address -> observed speed mask
    int speeds=0;
    QVector<Candidate> candidates;
    QJsonArray json() const;
};

class EndpointSurvey {
public:
    void accept(const Packet &p,u64 slot,u64 clockHz);
    void boundary(){++segment;}
    SurveyResult finish(u64 hz) const;
private:
    struct Sample {u64 count=0,ticks=0;};
    struct Entry {
        Candidate observed;
        u64 segment=0,slot=0,tick=0;
        int burst=0;
        QMap<int,Sample> cadence;
    };
    SurveyResult result;
    QMap<int,Entry> entries;
    u64 segment=1,tokenTick=0;
};
}
