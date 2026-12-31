#pragma once
#include "hardware.h"
#include "protocol.h"
#include "transport.h"

namespace uba {
// Command/response protocol over any ordered stream. Does not own the disk,
// page index, decoder or analysis plugins. One instance per live capture.
class CaptureClient {
public:
    CaptureClient(std::unique_ptr<Stream> stream, const CapturePolicy &policy);
    ~CaptureClient();
    void start(u32 ms,u64 run);
    void stop();
    QByteArray receive(); // empty = heartbeat
    void validate(const Stats &stats,const QVector<Boundary> &markers);
    u64 declaredCapabilities()const{return caps;}
private:
    std::unique_ptr<Stream> link;
    CapturePolicy policy;
    u64 run=0,caps=0;
    bool active=false,stopping=false;
    const char *blockTag() const;
};
}
