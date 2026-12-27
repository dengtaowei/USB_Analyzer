#pragma once
#include "controlpipe.h"
#include <QDataStream>
#include <QVector>
#include <QJsonObject>

namespace uba {
struct DescriptorNode {
    QString label,value;
    u64 seq=0;
    QVector<DescriptorNode> children;
    QJsonObject json()const;
};
struct DescriptorRead {
    u64 setup=0;
    int value=0,index=0,config=0,alt=0;
    QByteArray bytes;
    QMap<int,u64> packets;
    u64 packet(int byte)const;
};
struct DeviceDescriptors {
    int address=-1,speed=0;
    u64 first=0,last=0;
    QMap<u64,DescriptorRead> reads;
    void observe(int addr,int rate,const Request &r,int config,int alt);
    DescriptorNode tree()const;
    QString name()const;
};
QDataStream &operator<<(QDataStream &,const DeviceDescriptors &);
QDataStream &operator>>(QDataStream &,DeviceDescriptors &);
}
