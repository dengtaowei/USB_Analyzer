#include "audiocontroller.h"
#include <QtConcurrent>

namespace scopeui {
using namespace uba;
using namespace uba::iso;

AudioController::~AudioController(){cancel();}
void AudioController::cancel(){
    if(pending)*pending=true;
    pending.reset();
}
void AudioController::bind(const Snapshot &snapshot,int index){
    cancel();error.clear();
    if(!snapshot || session!=snapshot)views.clear();
    else if(current>=0)views[current]=cursor;
    session=snapshot;
    current=index;
    cursor=views.value(index);
    cache={};
    slice={};
}
void AudioController::viewport(FrameRange range,int width,bool select){
    struct Result { Slice slice; Hit hit; QString error; };
    cancel();error.clear();
    const auto &s=session->streams.at(current);
    auto stop=std::make_shared<std::atomic_bool>(false);
    auto query=[snapshot=session,index=current,range,width,select,stop]{
        Result result;
        try{
            const auto &source=snapshot->streams.at(index);
            const auto &pcm=source.audio.pcm;
            result.slice=WaveformQuery::range(pcm,source.fmt,range,width,stop.get());
            if(select && !*stop)result.hit=pcm.locate(source.fmt,range.begin);
        }catch(const Failure &e){result.error=e.text;}
        catch(const std::exception &e){result.error=QString::fromLocal8Bit(e.what());}
        return result;
    };
    auto publish=[this,stop,range,select](Result result){
        if(*stop)return;
        pending.reset();
        error=result.error;
        if(error.isEmpty()){
            if(select){
                cursor.hit=result.hit;
                cursor.target=0;
                cursor.selection=result.slice.total;
            }
            cursor.viewport=range;
            slice=std::move(result.slice);
        }
        if(changed)changed(select);
    };
    // Small edits are immediate. Long selections can fault many PCM pages.
    if((range.end-range.begin)*s.fmt.channels<=262144){
        publish(query());
        return;
    }
    pending=stop;
    auto watcher=new QFutureWatcher<Result>(this);
    connect(watcher,&QFutureWatcher<Result>::finished,this,[watcher,publish]{
        watcher->deleteLater();
        publish(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(query));
}
FrameRange AudioController::reveal(u64 frames,const Hit &hit)const{
    auto range=cursor.viewport;
    if(!frames || (hit.begin<range.end && hit.end>range.begin))return range;
    const auto span=range.end-range.begin;
    const auto first=qMin(frames-span,hit.begin-qMin(hit.begin,span/2));
    return {first,first+span};
}
u64 AudioController::frameAtTick(const PcmIndex &pcm,u64 tick){
    return pcm.frameAtTick(tick,cache);
}
}
