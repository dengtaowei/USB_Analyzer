#pragma once
#include "waveform.h"

namespace uba::iso {
QJsonObject exportWav(const Stream &,u64 hz,QString path,FrameRange range,double gainDb=0,bool fill=false,
                      const std::atomic_bool *cancel=nullptr);
}
