#pragma once
#include "iso.h"
#include <functional>
#include <QSet>

namespace uba::iso {
// Parse accepted EP0 transfers, not merely SETUP intent. Track each device
// independently. Class decoders only see committed alternate settings.
class Control {
public:
    std::function<void(int addr,int iface)> close;
    std::function<void(const Format&)> open;
    std::function<void(int addr,int endpoint,int clock,int value)> frequency;
    std::function<void(int addr,int endpoint,Kind kind,QString code,double value,QString note,u64 seq,u64 tick)> control;
    std::function<void()> configured;
    void feed(const Packet &p);
    void reset(bool forget);
private:
    struct Request {
        int type=0,request=0,value=0,index=0,size=0,next=Data1;
        u64 seq=0,tick=0;
        QByteArray body;
    };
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
        QMap<int,int> rates,clocks;
    };
    Packet data;
    QMap<int,Request> pending;
    QMap<int,Device> devices;
    static Config parse(const QByteArray &body,int addr,int speed);
    void apply(int addr,int speed,const Request &r);
    void select(Device &dev,int addr,int iface,int alt);
};
}
