#pragma once
#include "../protocol.h"
#include <QJsonObject>

namespace uba::control {
struct Fields {
    int type=0,request=0,value=0,index=0,size=0;
    static Fields decode(const QByteArray &);
    QByteArray bytes()const;
    QString description()const;
};
struct Pattern {
    Fields fields;
    quint8 enabled=255; // bit n selects wire byte n
    int address=-1;
    static quint8 fieldMask(int i){return i<2?1<<i:3<<(2*i-2);}
    static Pattern parse(QString);
    QString text()const;
    bool matches(const Fields &,int addr)const;
    QJsonObject step()const;
    static Pattern fromStep(QJsonObject); // hardware-validated EP0 SETUP
};
}
