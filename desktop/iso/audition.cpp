#include "audition.h"
#include <QtEndian>
namespace scopeui {
using namespace uba;
using namespace uba::iso;
Audition::Audition(QObject *parent):QObject(parent){
#ifdef USB_AUDIO_OUTPUT
    connect(&timer,&QTimer::timeout,this,[this]{
        try{pump();}catch(const Failure &e){stop();if(changed)changed(e.text);}
    });
#endif
}
Audition::~Audition(){changed={};stop();}
void Audition::stop(){
    timer.stop();
#ifdef USB_AUDIO_OUTPUT
    if(output)output->stop();
    output.reset();source=nullptr;sink=nullptr;cache.clear();pending.clear();
#endif
    state="stop";if(changed)changed({});
}
void Audition::pause(){
    require(state=="play","当前没有试听");
#ifdef USB_AUDIO_OUTPUT
    timer.stop();output->suspend();state="pause";if(changed)changed({});
#endif
}
void Audition::play(const Stream &stream,u64 first,u64 last,int ch){
#ifdef USB_AUDIO_OUTPUT
    if(state=="pause"){
        output->resume();timer.start(12);state="play";if(changed)changed({});return;
    }
    stop();
    const auto &f=stream.fmt;
    require(f.rate && first<last && last<=stream.audio.pcm.frames,"请先确认采样率及有效 PCM 选区");
    QAudioFormat format;
    format.setCodec("audio/pcm");format.setSampleRate(f.rate);format.setChannelCount(ch?1:f.channels);
    format.setSampleSize(16);format.setByteOrder(QAudioFormat::LittleEndian);format.setSampleType(QAudioFormat::SignedInt);
    auto device=QAudioDeviceInfo::defaultOutputDevice();
    require(!device.isNull() && device.isFormatSupported(format),"音频输出设备不支持该采样率或声道数");
    output.reset(new QAudioOutput(device,format));
    sink=output->start();
    if(!sink){stop();throw Failure{"无法启动音频输出"};}
    source=&stream;begin=cursor=first;end=last;channel=ch;
    block=stream.audio.pcm.blockFor(begin);row=0;
    state="play";timer.start(12);if(changed)changed({});
#else
    Q_UNUSED(stream);Q_UNUSED(first);Q_UNUSED(last);Q_UNUSED(ch);
    throw Failure{"构建时未安装 Qt Multimedia，无法试听"};
#endif
}
#ifdef USB_AUDIO_OUTPUT
void Audition::pump(){
    require(output->state()!=QAudio::StoppedState,"音频设备已停止");
    const auto &a=source->audio.pcm;
    const auto &f=source->fmt;
    const double factor=32768.*std::pow(10.,gainDb/20.)/scale(f);
    int budget=qMin(32768,output->bytesFree());
    while(budget>0){
        if(!pending.isEmpty()){
            int n=int(sink->write(pending.constData(),qMin(budget,pending.size())));
            require(n>=0,"试听写入失败");
            if(!n)return;
            pending.remove(0,n);budget-=n;
            continue;
        }
        if(cursor>=end){
            if(!loop){if(output->state()==QAudio::IdleState)stop();return;}
            cursor=begin;block=a.blockFor(begin);cache.clear();row=0;
        }
        if(row>=cache.size()){
            cache=a.chunks.block(block++);row=0;
        }
        auto &c=cache.at(row++);
        if(cursor>=c.frame+c.count)continue;
        const u64 last=qMin(end,c.frame+c.count);
        for(;cursor<last;++cursor){
            const char *p=c.pcm.constData()+(cursor-c.frame)*f.channels*f.slot;
            for(int i=0;i<f.channels;i++)if(!channel || i==channel-1){
                double v=sample(p+i*f.slot,f)*factor;
                auto word=qToLittleEndian(qint16(qRound(qBound(-32768.,v,32767.))));
                pending.append(reinterpret_cast<const char*>(&word),2);
            }
        }
    }
}
#endif
}
