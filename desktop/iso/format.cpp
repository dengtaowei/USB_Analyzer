#include "format.h"

namespace uba::iso {
QString Format::name()const{
    switch(kind){
    case Kind::Video:return "UVC";
    case Kind::Audio:return version==2?"UAC2":"UAC1";
    case Kind::Feedback:return "Feedback";
    default:return "ISO";
    }
}
}
