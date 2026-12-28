#pragma once
#include "pcm.h"
#include <atomic>

namespace uba::iso {
struct FrameRange {
    u64 begin=0,end=0;
    static FrameRange parse(const QString &value,u64 frames);
    QString text()const{return QString::number(begin)+":"+QString::number(end);}
};
struct WaveformQuery {
    static Slice range(const PcmIndex &,const Format &,FrameRange,int columns,
                       const std::atomic_bool *cancel=nullptr);
};
}
