#pragma once
#include "../controlpipe.h"
#include "hid.h"
#include <QStringList>

namespace uba::control {
struct Function {
    int iface=-1,alt=0,cls=0,sub=0,protocol=0;
    int reportLength=0;
    bool storage() const{return cls==8 && sub==6 && protocol==0x50;}
    QString label() const{
        auto name=storage()?QString("MSC BOT"):cls==3?QString("HID"):cls==1?QString("Audio"):
            cls==14?QString("Video"):cls==2 || cls==10?QString("CDC"):"Class 0x"+hex(cls,2);
        return QString("IF%1.%2 · ").arg(iface).arg(alt)+name;
    }
};
struct Endpoint {
    Function fn;
    int id=0,type=0,limit=0;
    bool tracked() const{return type==2 || (type==3 && limit<=1024);}
};
struct Config {
    QMap<int,Function> functions; // interface * 256 + alternate
    QVector<Endpoint> endpoints;
    QByteArray bytes;
    QVector<u64> sources;
    bool parse(const QByteArray &);
};
struct Diagnosis {
    QString code,message;
    QVector<u64> sources;
    bool warning=false;
    QString candidate;
    QString name()const{return candidate.isEmpty()?code:code+" · 候选 "+candidate;}
};
QString requestCode(const Fields &,const Function &fn={});
class Context {
    struct Report {
        HidLayout layout;
        QByteArray bytes;
        QMap<int,u64> packets;
        bool conflict=false;
        u64 source(int key)const;
    };
    QMap<int,Report> reports;
    QMap<int,int> indices;
    int count=-1,current=-1,msVendor=-1;
    bool conflict=false;
    u64 devicePacket=0,msPacket=0;
    QMap<int,int> alternates;
    QMap<int,Config> configs;
    const Config *configuration()const;
public:
    const Config *declared(int value)const;
    Diagnosis explain(const Fields &)const;
    void observe(const Request &);
};
}
