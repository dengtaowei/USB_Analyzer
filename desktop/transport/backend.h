#pragma once
#include "../transport.h"
#include <QString>
#include <QVector>

namespace uba {
struct DeviceInfo {
    QString id;
    StreamFactory open;
};

struct TransportBackend {
    enum class Status { Offline, Missing, Ready, Multiple };
    QString label;
    std::function<QVector<DeviceInfo>()> discover;

    Status status() const;
    StreamFactory opener() const;
};
}
