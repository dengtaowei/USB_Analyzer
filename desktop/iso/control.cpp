#include "control.h"
#include <QtEndian>

namespace uba::iso {
static int u8(const QByteArray &b,int off){return quint8(b.at(off));}
static int le16(const QByteArray &b,int off){return qFromLittleEndian<quint16>(b.constData()+off);}
static u32 le32(const QByteArray &b,int off){return qFromLittleEndian<u32>(b.constData()+off);}
static int le24(const QByteArray &b,int off){return le16(b,off)+(u8(b,off+2)<<16);}

Control::Config Control::parse(const QByteArray &b,int addr,int speed){
    Config cfg;
    Format f;
    int cls=-1,sub=0,videoFormat=0;
    QMap<int,int> clocks;
    for(int pos=0;pos<b.size();){
        const int len=u8(b,pos);
        if(len<2 || pos+len>b.size())return {};
        auto d=b.mid(pos,len);
        pos+=len;
        int type=u8(d,1);
        if(type==4){
            if(len<9)return {};
            cls=u8(d,5);sub=u8(d,6);videoFormat=0;
            f=Format{}; f.addr=addr; f.speed=speed;
            f.iface=u8(d,2); f.alt=u8(d,3);
            if(cls==14 && sub==2)f.kind=Kind::Video;
            if(cls==1 && sub==2 && (u8(d,7)==0 || u8(d,7)==32)){
                f.kind=Kind::Audio; f.version=u8(d,7)?2:1;
            }
        }else if(type==0x24 && len>=3){
            int st=u8(d,2);
            if(cls==14 && sub==1 && st==2 && len>=8 && le16(d,4)==0x0201)
                cfg.cameras.insert(u8(d,3)*256+f.iface);
            if(cls==1 && sub==1 && len>=4){
                int key=u8(d,3)*256+f.iface;
                if(st==6)cfg.features.insert(key);
                if(st==10)cfg.clockSources.insert(key);
            }
            if(cls==1 && sub==1 && st==2 && len>=17)clocks[u8(d,3)]=u8(d,7);
            if(cls==1 && sub==1 && st==3 && len>=12)clocks[u8(d,3)]=u8(d,8);
            if(f.kind==Kind::Video){
                if((st==4 || st==6 || st==16) && len>=5){
                    videoFormat=u8(d,3);
                    const int k=f.iface*256+videoFormat;
                    cfg.encodings[k]=st==6?"MJPEG":len>=9?QString::fromLatin1(d.mid(5,4)):"";
                }else if((st==5 || st==7 || st==17) && len>=9){
                    const int k=(f.iface*256+videoFormat)*256+u8(d,3);
                    cfg.dimensions[k]={le16(d,5),le16(d,7)};
                }
            }else if(f.kind==Kind::Audio){
                if(st==1 && len>=7){
                    f.terminal=u8(d,3);
                    if(f.version==1)f.pcm=le16(d,5)==1;
                    if(f.version==2 && len>=16){
                        f.pcm=(le32(d,6)&1)!=0; f.channels=u8(d,10);
                    }
                }
                if(st==2 && len>=6 && u8(d,3)==1){
                    if(f.version==1 && len>=8){
                        f.channels=u8(d,4);f.slot=u8(d,5);f.bits=u8(d,6);
                        if(len>=11 && u8(d,7)==1)f.rate=le24(d,8);
                    }else if(f.version==2){f.slot=u8(d,4);f.bits=u8(d,5);}
                }
            }
        }else if(type==5 && len>=7 && cls>=0 && (u8(d,3)&3)==1){
            Format e=f;
            e.endpoint=u8(d,2);e.sync=(u8(d,3)>>2)&3;e.usage=(u8(d,3)>>4)&3;
            int packet=le16(d,4);
            e.maxPacket=packet&2047;e.transactions=1+((packet>>11)&3);e.interval=u8(d,6);
            if(!(e.endpoint&15) || (e.endpoint&0x70) || !e.maxPacket || e.maxPacket>(speed==2?1024:1023) ||
               e.interval<1 || e.interval>16 || e.transactions>3 || (speed!=2 && e.transactions!=1))continue;
            if(e.kind==Kind::Audio && e.usage==1)e.kind=Kind::Feedback;
            if(cfg.endpoints.size()<512)cfg.endpoints.append(e);
        }
    }
    for(auto &e:cfg.endpoints)
        if(e.version==2)e.clock=clocks.value(e.terminal);
    return cfg;
}
void Control::select(Device &dev,int addr,int iface,int alt){
    close(addr,iface);
    auto cfg=dev.configs.constFind(dev.selected);
    if(cfg==dev.configs.cend())return;
    for(auto e:cfg->endpoints){
        if(e.alt!=alt || (iface>=0 && e.iface!=iface))continue;
        auto commit=dev.commits.value(e.iface);
        if(e.kind==Kind::Video && commit.size()>=8){
            const int k=e.iface*256+u8(commit,2);
            auto wh=cfg->dimensions.value(k*256+u8(commit,3));
            e.width=wh.first;e.height=wh.second;e.encoding=cfg->encodings.value(k);
            e.frame100ns=le32(commit,4);
        }
        if(e.kind==Kind::Audio){
            if(e.version==1)e.rate=dev.rates.value(e.endpoint,e.rate);
            else if(e.clock)e.rate=dev.clocks.value(e.clock,e.rate);
        }
        open(e);
    }
}
void Control::apply(int addr,int speed,const Request &r){
    auto &d=devices[addr];
    int id=r.index&255;
    auto &b=r.body;
    const auto cfg=d.configs.constFind(d.selected);
    auto log=[&](Kind kind,QString code,double value,QString unit,int endpoint=-1){
        const auto target=endpoint<0?QString("IF%1 · 单元 %2").arg(id).arg(r.index>>8):
            QString("EP%1").arg(endpoint&15);
        control(addr,endpoint,kind,code,value,target+"   "+unit,r.seq,r.tick);
    };
    if(r.type==0 && r.request==5 && r.value<128){
        close(r.value,-1);devices.remove(r.value);
    }else if(r.type==0x80 && r.request==6 && (r.value>>8)==2 &&
             b.size()>=9 && u8(b,1)==2 && le16(b,2)==b.size()){
        int value=u8(b,5);
        if(!value || (d.configs.size()>=8 && !d.configs.contains(value)))return;
        d.configs[value]=parse(b,addr,speed);configured();
    }else if(r.type==0 && r.request==9){
        d.selected=r.value;d.commits.clear();d.rates.clear();d.clocks.clear();
        select(d,addr,-1,0);
    }else if(r.type==1 && r.request==11){
        // A trace can start with a descriptor query after enumeration.
        if(d.selected<0 && d.configs.size()==1)d.selected=d.configs.firstKey();
        select(d,addr,id,r.value);
    }else if(r.type==0x21 && r.request==1 && cfg!=d.configs.cend() && cfg->cameras.contains(r.index)){
        if(r.value==0x300 && b.size()==1)log(Kind::Video,"AE_PRIORITY",u8(b,0),u8(b,0)?"允许动态帧率":"固定帧率策略");
        if(r.value==0x200 && b.size()==1)log(Kind::Video,"AE_MODE",u8(b,0),"曝光模式");
        if(r.value==0x400 && b.size()==4)log(Kind::Video,"EXPOSURE",le32(b,0)*.1,"ms");
    }else if(r.type==0x21 && r.request==1 && cfg!=d.configs.cend() && cfg->features.contains(r.index)){
        auto channel=QString("通道 %1").arg(r.value&255);
        if((r.value>>8)==1 && b.size()==1)log(Kind::Audio,"MUTE",u8(b,0),channel);
        if((r.value>>8)==2 && b.size()==2)log(Kind::Audio,"VOLUME",qint16(le16(b,0))/256.,channel+" · dB");
    }else if(r.type==0x21 && r.request==1 && r.value==0x200 && b.size()>=8 && r.index<256){
        d.commits[id]=b.left(48);
    }else if((r.type==0x22 || r.type==0xa2) && (r.request==1 || r.request==0x81)
             && r.value==0x100 && b.size()==3){
        d.rates[id]=le24(b,0);frequency(addr,id,0,d.rates[id]);
        if(r.type==0x22)log(Kind::Audio,"SAMPLE_RATE",d.rates[id],"Hz",id);
    }else if((r.type==0x21 || r.type==0xa1) && r.request==1 && r.value==0x100 &&
             cfg!=d.configs.cend() && cfg->clockSources.contains(r.index) &&
             (r.index>>8) && b.size()==4 && le32(b,0)<=10000000){
        int clock=r.index>>8;
        d.clocks[clock]=int(le32(b,0));frequency(addr,-1,clock,d.clocks[clock]);
        if(r.type==0x21)log(Kind::Audio,"CLOCK_RATE",d.clocks[clock],"Hz");
    }
}

void Control::feed(const Packet &p){
    if(p.ep!=0 || p.addr<0)return;
    if(p.pid==Setup){pending.remove(p.addr);return;}
    if(p.pid==Stall){pending.remove(p.addr);return;}
    if(p.data()){data=p;return;}
    if(p.bad() || (p.pid!=Ack && !(p.pid==Nyet && p.token==Out)) ||
       data.bad() || data.seq+1!=p.seq || data.addr!=p.addr || data.tokenSeq!=p.tokenSeq)return;
    const auto &b=data.raw;
    if(data.isSetup()){
        Request r;
        r.seq=data.seq;r.tick=data.tick;
        r.type=u8(b,1);r.request=u8(b,2);r.value=le16(b,3);
        r.index=le16(b,5);r.size=le16(b,7);
        pending[p.addr]=r;
        return;
    }
    auto it=pending.find(p.addr);
    if(it==pending.end())return;
    const int direction=(it->type&128)?In:Out;
    if(p.token!=direction){
        if(p.pid==Ack && data.pid==Data1 && b.size()==3 &&
           (direction==In || it->body.size()==it->size))apply(p.addr,p.speed,*it);
        pending.erase(it);
    }else if(data.pid==it->next && b.size()-3<=it->size-it->body.size()){
        it->body.append(b.constData()+1,b.size()-3);
        it->next=it->next==Data1?Data0:Data1;
    }
}
void Control::reset(bool forget){
    pending.clear();data=Packet{};
    if(forget)devices.clear();
}
}
