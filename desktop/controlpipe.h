#pragma once
#include "control/setup.h"
#include "protocol.h"
#include <QMap>
#include <optional>

namespace uba {
// A decoded SETUP is observable even if its status never succeeds. Only
// Completed requests may change device state, including the ISO configuration.
struct Request : control::Fields {
    enum class Outcome { Pending, Completed, Stalled, Interrupted, Gap, Incomplete };
    Outcome outcome=Outcome::Pending;
    int next=Data1;
    u64 first=0,seq=0,tick=0,last=0,tokenTick=0,lastTick=0,naks=0;
    bool setupAck=false,hasData=false;
    QByteArray body;
    QMap<int,u64> packets; // descriptor offsets -> observed DATA sequence numbers
    bool completed()const{return outcome==Outcome::Completed;}
    QString status()const;
};
class ControlPipe {
    QMap<int,Request> pending;
    Packet data;
    u64 setupTick=0;
public:
    u64 owner(int addr)const{
        const auto it=pending.constFind(addr);
        return it==pending.cend()?0:it->first;
    }
    std::optional<Request> feed(const Packet &);
    QMap<int,Request> drain(Request::Outcome reason);
    void reset(){pending.clear();data={};}
};
}
