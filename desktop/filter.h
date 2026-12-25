#pragma once
#include "protocol.h"
#include <functional>

namespace uba {
struct Filter {
    int pid=-1,addr=-1,ep=-1;
    bool hideSof=true,errors=false;
    QVector<std::function<bool(const Packet &)>> tests;
    void parse(QString input);
    bool accepts(const Packet &p) const;
};
}
