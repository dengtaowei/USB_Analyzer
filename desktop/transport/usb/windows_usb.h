#pragma once
#include "usb.h"

namespace uba::usb {
std::unique_ptr<Stream> openWindows(DeviceSpec spec,const QString &path);
}
