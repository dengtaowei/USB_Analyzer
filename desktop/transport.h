#pragma once
#include <QByteArray>
#include <functional>
#include <memory>

namespace uba {
// Submit one whole request. Read exactly n bytes. Fail on interruption.
struct Stream {
    virtual ~Stream()=default;
    virtual void send(const QByteArray &data)=0;
    virtual QByteArray read(int n)=0;
};
using StreamFactory=std::function<std::unique_ptr<Stream>()>;
}
