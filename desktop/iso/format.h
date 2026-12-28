#pragma once
#include <QString>

namespace uba::iso {
enum class Kind { Generic, Video, Audio, Feedback };
struct Format {
    Kind kind=Kind::Generic;
    int addr=0, endpoint=0, iface=0, alt=0, speed=2, interval=1;
    int maxPacket=0, transactions=1, sync=0, usage=0, version=0;
    int channels=0, slot=0, bits=0, rate=0, terminal=0, clock=0;
    int width=0,height=0;
    quint32 frame100ns=0;
    bool manual=false,pcm=false;
    QString encoding;
    bool in() const {return endpoint&128;}
    int key() const {return addr*256+endpoint;}
    int period() const {return 1<<(interval-1);}
    int quantum() const {return speed==2?8000:1000;}
    QString name() const;
};
}
