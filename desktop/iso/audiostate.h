#pragma once
#include "format.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QVector>
#include <optional>
#include <tuple>

namespace uba::iso {
enum class AudioRequest { Interface, SampleRate, ClockRate, Mute, Volume, AutoGain, Gain };
enum class Attribute { Current, Min, Max, Resolution, Range };

struct AudioControlEvent {
    struct Range { double minimum,maximum,resolution; };
    AudioRequest type=AudioRequest::Interface;
    Attribute attribute=Attribute::Current;
    int address=0,request=0,endpoint=-1,iface=-1,alt=-1,entity=0,channel=0;
    quint64 seq=0,last=0,tick=0,completedTick=0;
    bool read=false,completed=false,descriptor=false;
    QString status;
    std::optional<double> raw;
    QVector<Range> ranges;
    bool affects(const Format &f)const;
    bool rate()const{return type==AudioRequest::SampleRate || type==AudioRequest::ClockRate;}
    QJsonObject json()const;
};

// Device state is independent of the bounded display journal. Stream snapshots
// share Qt containers until the next control transfer changes the device.
class AudioControlState {
public:
    void accept(const AudioControlEvent &event);
    int effectiveRate(const Format &format)const;
    const QVector<AudioControlEvent> &events()const{return history;}
    QJsonArray historyJson(const Format &format)const;
    QJsonObject stateJson(const Format &format)const;
private:
    using Key=std::tuple<AudioRequest,int,int,int,int,Attribute>;
    QMap<Key,AudioControlEvent> current;
    QVector<AudioControlEvent> history;
    bool overflow=false;
};
}
