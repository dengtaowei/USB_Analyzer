#pragma once
#include "iso.h"
#include "../controlpipe.h"
#include <functional>
#include <QSet>

namespace uba::iso {
// Parse accepted EP0 transfers, not merely SETUP intent. Track each device
// independently. Class decoders only see committed alternate settings.
class Control {
public:
    std::function<void(int addr,int iface)> close;
    std::function<void(const Format&)> open;
    std::function<void(int addr,int endpoint,Kind kind,QString code,double value,QString note,u64 seq,u64 tick)> control;
    std::function<void()> configured;
    std::function<void(const AudioControlEvent &)> observed;
    const AudioControlState &audio(int addr){return devices[addr].audio;}
    void feed(const Packet &p);
    void drain(Request::Outcome reason);
    void record(int addr,const Request &r);
    void reset(bool forget);
private:
    struct Config {
        QVector<Format> endpoints;
        QMap<int,QPair<int,int>> dimensions;
        QMap<int,QString> encodings;
        QSet<int> cameras,features,clockSources;
    };
    struct Device {
        int selected=-1;
        QMap<int,Config> configs;
        QMap<int,QByteArray> commits;
        AudioControlState audio;
    };
    ControlPipe pipe;
    QMap<int,Device> devices;
    static Config parse(const QByteArray &body,int addr,int speed);
    void apply(int addr,int speed,const Request &r);
    void select(Device &dev,int addr,int iface,int alt);
};
}
