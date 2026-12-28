#pragma once
#include "waveform.h"
#include <optional>

namespace scopeui {
struct AudioAction {
    enum class Type { Select, Viewport, Channel, Origin, Gain, Low, Loop, Scale,
                      Play, Pause, Stop, Locate, Export };
    enum class Target { Data, Token, Sof, Packet, Control };
    enum class Export { Original, Filled, Gain };
    Type type;
    uba::iso::FrameRange range;
    int value=0,duration=0;
    Target target=Target::Data;
    std::optional<uba::u64> offset;
    Export mode=Export::Original;
    QString path;
};
}
