#pragma once
#include "session.h"
#include <QJsonObject>

namespace uba {
// Packet-record estimate. No archive writes or device I/O.
QJsonObject previewPolicy(const Session &,const Stats &,const CapturePolicy &,
                          const std::atomic<bool> *cancel=nullptr);
QString previewText(const QJsonObject &);
}
