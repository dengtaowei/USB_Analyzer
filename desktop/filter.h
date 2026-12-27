#pragma once
#include "protocol.h"
#include <functional>

namespace uba {
struct Filter {
    int pid=-1,addr=-1,ep=-1;
    bool hideSof=true,hideNak=false,errors=false;
    QVector<std::function<bool(const Packet &)>> tests;
    void parse(QString input);
    bool accepts(const QVector<Packet> &page,int index,u64 trailingNak=0) const;
};
}
