#pragma once
#include "audiocontroller.h"
#include <QRect>
class QWidget;

namespace scopeui {
// Projection and painting only. Rendering cannot change the active selection.
struct WavePlot {
    uba::u64 lowTick=0,highTick=0,hz=0;
    int width=1,anchor=-1,drag=-1,floorDb=-60,durationMs=100;
    double multiplier=1;
    bool firstSample=false;
    QVector<QPair<QRect,uba::u64>> controlLabels;
    int x(uba::u64 tick)const;
    uba::u64 tickAt(int pos)const;
    void paint(QWidget *,const uba::iso::Stream &,const AudioController &);
};
}
