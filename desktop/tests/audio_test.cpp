#include "iso/audiocontroller.h"
#include <QCoreApplication>
#include <QThreadPool>
#include <QTimer>
#include <cstdio>

using namespace uba;
using namespace uba::iso;
using namespace scopeui;

namespace {
void testState(){
    AudioControlState controls;
    Format f;f.addr=1;f.version=1;f.endpoint=129;f.rate=48000;
    AudioControlEvent event;
    event.address=1;event.type=AudioRequest::SampleRate;
    event.endpoint=129;event.completed=true;event.raw=44100;
    controls.accept(event);
    event.endpoint=130;event.raw=96000;
    controls.accept(event);
    for(int i=0;i<260;++i){
        event.endpoint=129;event.completed=false;
        controls.accept(event);
    }
    require(controls.effectiveRate(f)==44100,"Lost committed EP1 rate");
    f.endpoint=130;
    require(controls.effectiveRate(f)==96000,"Cross-endpoint rate leak");
    require(controls.events().size()==256,"Unbounded event preview");
}

void testQueries(){
    auto report=std::make_shared<Report>();
    Stream s;
    s.fmt.kind=Kind::Audio;s.fmt.channels=1;s.fmt.bits=16;s.fmt.slot=2;
    auto &pcm=s.audio.pcm;
    for(u64 i=0;i<16384;++i){
        Chunk c;
        c.first=3*i+1;c.last=c.first+1;
        c.count=32;c.tick=i*2000;c.span=1000;
        c.pcm=QByteArray(64,0);c.pcm[0]=char(42);
        c.parts[0]={c.first,c.last,c.tick,64};
        pcm.append(s.fmt,c);
        pcm.gap({c.last+1,c.last+1,c.tick+1000,0,0,0,"CAPTURE_GAP"});
    }
    const auto full=WaveformQuery::range(pcm,s.fmt,{0,pcm.frames},256);
    require(full.bins.size()<=512,"Drawing work grew with the number of gaps");
    require(full.total.levels[0].count==pcm.frames && full.total.levels[0].peak()==42,"Incorrect aggregate");
    auto zoom=WaveformQuery::range(pcm,s.fmt,{0,64},256);
    require(zoom.bins.size()==64 && zoom.bins[31].segment!=zoom.bins[32].segment,"Zoom crossed a gap");
    report->streams={s,s};
    AudioController model;
    model.bind(report,0);
    model.viewport({3,19},100,true);
    model.cursor.channel=1;
    model.viewport({0,pcm.frames},100,false);
    require(model.busy(),"Large query ran on the calling thread");
    model.bind(report,1);
    model.viewport({30,40},100,true);
    QThreadPool::globalInstance()->waitForDone();
    QCoreApplication::processEvents();
    require(model.cursor.selected().text()=="30:40","Stale query replaced a new selection");
    model.bind(report,0);
    require(model.cursor.selected().text()=="3:19" && model.cursor.channel==1,"Lost per-stream selection");
    QEventLoop loop;
    model.changed=[&](bool){loop.quit();};
    model.viewport({0,pcm.frames},256,false);
    QTimer::singleShot(10000,&loop,&QEventLoop::quit);
    loop.exec();
    require(!model.busy() && model.error.isEmpty() && model.cursor.viewport.end==pcm.frames,"Missing query result");
    require(model.cursor.selected().text()=="3:19","Viewport changed the export range");
    model.bind(std::make_shared<Report>(*report),0);
    require(!model.cursor.selection.end && !model.cursor.channel,"Leaked previous session state");
}
}

int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    try{testState();testQueries();}
    catch(const Failure &e){qCritical("%s",qPrintable(e.text));return 1;}
    std::puts("Qt audio state and waveform PASS");
    return 0;
}
