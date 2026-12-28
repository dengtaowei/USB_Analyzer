#pragma once
#include "iso.h"
#include "waveform.h"
#include <QObject>
#include <functional>

namespace scopeui {
struct AudioViewState {
    uba::iso::FrameRange viewport;
    uba::iso::Bin selection;
    uba::iso::Hit hit;
    uba::u64 target=0;
    int channel=0;
    uba::iso::FrameRange selected()const{return {selection.begin,selection.end};}
};

// One small cursor per stream in the current snapshot. Only the active view
// retains drawing data and a PCM block for mouse inspection.
class AudioController final:public QObject {
public:
    void bind(const uba::iso::Snapshot &snapshot,int index);
    ~AudioController() override;
    void viewport(uba::iso::FrameRange,int width,bool select);
    bool busy()const{return bool(pending);}
    QString error;
    std::function<void(bool selected)> changed;
    uba::iso::FrameRange reveal(uba::u64 frames,const uba::iso::Hit &)const;
    uba::u64 frameAtTick(const uba::iso::PcmIndex &,uba::u64 tick);
    AudioViewState cursor;
    uba::iso::Slice slice;
private:
    uba::iso::Snapshot session;
    std::shared_ptr<std::atomic_bool> pending;
    void cancel();
    QMap<int,AudioViewState> views;
    int current=-1;
    uba::iso::PcmIndex::BlockCache cache;
};
}
