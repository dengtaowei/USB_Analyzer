#include "usb.h"

namespace uba::usb {
TransportBackend backend(DeviceSpec spec){return {spec.label,{}};}
}
