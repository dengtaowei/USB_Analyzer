#pragma once
#include <QByteArray>
#include <QMap>
#include <QString>

namespace uba::control {
struct ReportSize {
    int bits=0,offset=0;
    int bytes(int id)const{return (bits+7)/8+(id!=0);}
};
struct HidLayout {
    QMap<int,ReportSize> reports; // report type << 8 | id
    QString error;
    static HidLayout parse(const QByteArray &);
    static QString label(int key);
};
}
