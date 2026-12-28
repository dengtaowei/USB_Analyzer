#pragma once
#include "usb.h"

namespace uba::usb {
struct Location {int bus,address;};
QVector<DeviceInfo> discoverLinux(DeviceSpec spec,const QString &sysfs);
std::unique_ptr<Stream> openLinux(DeviceSpec spec,Location target);
}
