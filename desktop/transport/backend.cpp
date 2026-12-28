#include "backend.h"
#include "../failure.h"

namespace uba {
TransportBackend::Status TransportBackend::status() const {
    if(!discover)return Status::Offline;
    auto count=discover().size();
    return count==0?Status::Missing:count==1?Status::Ready:Status::Multiple;
}

StreamFactory TransportBackend::opener() const {
    // A session may outlive a UI refresh. Resolve the unique target again
    // on the worker thread, then open exactly that candidate.
    return [backend=*this]() -> std::unique_ptr<Stream> {
        require(bool(backend.discover),"当前平台仅支持离线文件");
        auto devices=backend.discover();
        require(devices.size()==1,QString("需要一台已连接的 %1").arg(backend.label));
        return devices.first().open();
    };
}
}
