#pragma once
#include "traffic.h"

namespace uba {
// One active BOT command per storage interface. Retain only the sense header.
class Bot {
    u64 start=0;
    u32 tag=0,expected=0;
    u64 moved=0,tick=0,naks=0;
    int operation=0,lun=0,previousLun=-1,out=-1;
    u64 previousFailure=0;
    bool input=false;
    QString command;
    QByteArray sense;
public:
    u64 owner()const{return start;}
    void nak(){if(start)++naks;}
    void data(const Packet &p,u64 last,TrafficReport &report);
    void interrupt(int addr,u64 last,TrafficReport &report);
};
}
