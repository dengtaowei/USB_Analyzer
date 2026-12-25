#pragma once
#include "protocol.h"
#include <memory>

namespace uba {
struct Stream {
    virtual ~Stream()=default;
    virtual void send(const QByteArray &data)=0;
    virtual QByteArray read(int n)=0;
};
int deviceCount();
std::unique_ptr<Stream> connectUsb();
}
