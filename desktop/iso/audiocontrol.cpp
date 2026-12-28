#include "control.h"
#include <QtEndian>

namespace uba::iso {
void Control::drain(Request::Outcome reason){
    auto pending=pipe.drain(reason);
    for(auto i=pending.cbegin();i!=pending.cend();++i)record(i.key(),i.value());
}

// Preserve intent even when the status stage failed. A feature-unit address
// belongs to the audio control interface, not the streaming interface.
void Control::record(int addr,const Request &r){
    const int id=r.index&255,entity=r.index>>8,selector=r.value>>8;
    const bool read=r.type&128;
    AudioControlEvent event;
    event.address=addr;event.seq=r.first;event.last=r.last;
    event.tick=r.tokenTick;event.completedTick=r.lastTick;
    event.status=r.status();event.completed=r.completed();
    event.read=read;event.request=r.request;
    auto publish=[&]{
        devices[addr].audio.accept(event);
        if(observed)observed(event);
    };
    if(r.type==1 && r.request==11 && !r.size && r.value<256 && !entity){
        event.iface=id;event.alt=r.value;
        publish();return;
    }
    if((r.type&127)!=0x21 && (r.type&127)!=0x22)return;
    if(r.request!=1 && !(read && (r.request==2 || (r.request>=0x81 && r.request<=0x84))))return;
    const auto &device=devices[addr];
    auto cfg=device.configs.constFind(device.selected);
    const bool known=cfg!=device.configs.cend();
    const bool range=read && r.request==2;
    int bytes=0;
    bool db=false;
    if((r.type&127)==0x22 && r.value==0x100 && !entity){
        event.type=AudioRequest::SampleRate;bytes=3;event.endpoint=id;
    }else if((r.type&127)==0x21 && entity){
        event.iface=id;event.entity=entity;event.channel=r.value&255;
        if(selector==1 && (known?cfg->clockSources.contains(r.index):r.size==4)){
            event.type=AudioRequest::ClockRate;bytes=4;
        }else{
            if(known && !cfg->features.contains(r.index))return;
            if(selector==1){event.type=AudioRequest::Mute;bytes=1;}
            else if(selector==2){event.type=AudioRequest::Volume;bytes=2;db=true;}
            else if(selector==7){event.type=AudioRequest::AutoGain;bytes=1;}
            else if(selector==11){event.type=AudioRequest::Gain;bytes=2;db=true;}
            else return;
        }
        event.descriptor=known;
    }else return;
    if(!range && r.size!=bytes)return;
    if(r.request==0x82)event.attribute=Attribute::Min;
    if(r.request==0x83)event.attribute=Attribute::Max;
    if(r.request==0x84)event.attribute=Attribute::Resolution;
    auto raw=[&](int pos)->double{
        quint32 n=0;
        for(int i=0;i<bytes;++i)n|=u32(quint8(r.body.at(pos+i)))<<(8*i);
        return db?double(qint16(n)):double(n);
    };
    if(range){
        event.attribute=Attribute::Range;
        if(r.body.size()>=2){
            int n=qFromLittleEndian<quint16>(r.body.constData());
            if(r.body.size()==2+n*bytes*3)for(int i=0;i<qMin(64,n);++i){
                int off=2+i*bytes*3;
                event.ranges.append(AudioControlEvent::Range{raw(off),raw(off+bytes),raw(off+2*bytes)});
            }
        }
    }else if(r.body.size()==bytes){
        event.raw=raw(0);
    }
    publish();
    if(event.completed && !read && event.rate() && event.raw && *event.raw>0 && *event.raw<=10000000){
        const bool clock=event.type==AudioRequest::ClockRate;
        const auto label=clock?QString("IF%1 · 单元 %2").arg(id).arg(entity):QString("EP%1").arg(id&15);
        control(addr,event.endpoint,Kind::Audio,clock?"CLOCK_RATE":"SAMPLE_RATE",*event.raw,label+"   Hz",r.seq,r.tick);
    }
}
}
