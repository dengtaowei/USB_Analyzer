#pragma once
#include "../backend.h"
#include "../../failure.h"

namespace uba::usb {
struct DeviceSpec {
    const char *label;
    quint16 vid, pid;
    const char *serial;
    unsigned timeoutMs;

    QString vendorHex() const {return QString::number(vid,16).rightJustified(4,'0');}
    QString productHex() const {return QString::number(pid,16).rightJustified(4,'0');}
};

// Platform implementations supply discovery and defer opening until capture.
TransportBackend backend(DeviceSpec spec);

struct BulkEndpoints {
    quint8 in=0,out=0;
    void add(quint8 address, bool bulk, int maxPacket){
        require(bulk && (maxPacket==64 || maxPacket==512) && (address&0x0f),"上传端点不匹配");
        auto &slot=(address&0x80)?in:out;
        require(!slot,"上传端点方向重复");
        slot=address;
    }
};
}
