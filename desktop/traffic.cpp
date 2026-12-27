#include "traffic.h"
#include "controlpipe.h"
#include "bot.h"
#include <QtEndian>
#include <QSet>

namespace uba {
namespace {
struct Function {
    int iface=-1,alt=0,cls=0,sub=0,protocol=0;
    bool storage() const{return cls==8 && sub==6 && protocol==0x50;}
    QString label() const{
        auto name=storage()?QString("MSC BOT"):cls==3?QString("HID"):cls==1?QString("Audio"):
            cls==14?QString("Video"):cls==2 || cls==10?QString("CDC"):"Class 0x"+hex(cls,2);
        return QString("IF%1.%2 · ").arg(iface).arg(alt)+name;
    }
};
struct Endpoint {
    Function fn;
    int id=0,type=0,limit=0;
    bool tracked() const{return type==2 || (type==3 && limit<=1024);}
};
struct Config {
    QMap<int,Function> functions; // interface * 256 + alternate
    QVector<Endpoint> endpoints;
    bool parse(const QByteArray &b){
        auto p=reinterpret_cast<const unsigned char*>(b.constData());
        if(b.size()<9 || p[0]!=9 || p[1]!=2 || !p[5] || qFromLittleEndian<quint16>(p+2)!=b.size())return false;
        Function fn;
        int left=0;
        QSet<int> ids,interfaces;
        for(int i=9;i<b.size();){
            const auto d=p+i;
            if(i+2>b.size() || d[0]<2 || i+d[0]>b.size())return false;
            if(d[1]==4){
                if(d[0]<9 || left || functions.size()>=256)return false;
                fn={d[2],d[3],d[5],d[6],d[7]};
                int key=fn.iface*256+fn.alt;
                if(functions.contains(key))return false;
                functions[key]=fn;interfaces.insert(fn.iface);ids.clear();left=d[4];
            }else if(d[1]==5){
                if(d[0]<7 || !left || !(d[2]&15) || (d[2]&0x70) || ids.contains(d[2]))return false;
                const int size=qFromLittleEndian<quint16>(d+4);
                if(endpoints.size()>=512 || !(size&2047))return false;
                endpoints.append({fn,d[2],d[3]&3,size});ids.insert(d[2]);--left;
            }
            i+=d[0];
        }
        return !left && interfaces.size()==p[4];
    }
};
struct Pipe {
    Endpoint endpoint;
    u64 first=0,last=0,bytes=0,packets=0,naks=0,stalls=0;
    u64 begin=0,length=0,observed=0,startTick=0,endTick=0,waiting=0;
    int expected=-1;
    Observation summary(int address,int key) const{
        auto &e=endpoint;
        QString label=e.type?e.fn.label()+" · "+QStringList{"Control","ISO","Bulk","Interrupt"}[e.type]+
            QString(" · MPS %1").arg(e.limit&2047):"未见有效配置 · 仅统计观察到的 DATA";
        return {first,last,bytes,address,key,EventKind::Endpoint,
            label+QString(" · %1 包 · NAK %2 · STALL %3").arg(packets).arg(naks).arg(stalls),0,UINT64_MAX,0,naks};
    }
    Packet attempt;
};
struct Device {
    QMap<int,Config> configs;
    int selected=0;
    QMap<int,int> alt;
    QMap<int,Pipe> pipes;
    QMap<int,Bot> bot;
    DeviceDescriptors descriptors;
    Function function(int id) const{
        auto it=configs.constFind(selected);
        return it==configs.cend()?Function{}:it->functions.value(id*256+alt.value(id));
    }
    void select(int iface=-1){
        if(iface<0){pipes.clear();bot.clear();alt.clear();}
        else{
            bot.remove(iface);
            for(auto i=pipes.begin();i!=pipes.end();)
                if(i->endpoint.fn.iface==iface || i->endpoint.fn.iface<0)i=pipes.erase(i);else ++i;
        }
        auto cfg=configs.constFind(selected);
        if(cfg==configs.cend())return;
        for(auto &ep:cfg->endpoints){
            if((iface<0 || iface==ep.fn.iface) && alt.value(ep.fn.iface)==ep.fn.alt){
                Pipe pipe;pipe.endpoint=ep;pipe.expected=Data0;
                if(pipes.contains(ep.id))pipe={}; // ambiguous descriptors cannot bind a class
                pipes[ep.id]=pipe;
            }
        }
    }
};
QString requestCode(const Request &q,const Function &fn){
    if((q.type&0x60)==0){
        switch(q.request){
        case 0:return "GET_STATUS";
        case 1:return "CLEAR_FEATURE";
        case 3:return "SET_FEATURE";
        case 5:return "SET_ADDRESS";
        case 6:return "GET_DESCRIPTOR";
        case 8:return "GET_CONFIGURATION";
        case 9:return "SET_CONFIGURATION";
        case 10:return "GET_INTERFACE";
        case 11:return "SET_INTERFACE";
        }
    }
    if((q.type&0x7f)==0x21){
        if(fn.storage() && q.type==0x21 && q.request==255)return "BULK_ONLY_RESET";
        if(fn.storage() && q.type==0xa1 && q.request==254)return "GET_MAX_LUN";
        if(fn.cls==3){
            if(q.request==1)return "HID_GET_REPORT";
            if(q.request==9)return "HID_SET_REPORT";
            if(q.request==10)return "HID_SET_IDLE";
        }
        if(fn.cls==2 && fn.sub==2){
            if(q.request==32)return "CDC_SET_LINE_CODING";
            if(q.request==33)return "CDC_GET_LINE_CODING";
            if(q.request==34)return "CDC_SET_CONTROL_LINE_STATE";
        }
    }
    return "REQUEST_0X"+hex(q.request,2);
}
}
struct Traffic::Impl {
    TrafficReport report;
    ControlPipe control;
    QMap<int,Device> devices;
    Packet token,data;
    u64 last=0,owner=0;
    bool barrier=true;
    void archive(const Device &d){
        if(d.descriptors.first)report.history.append(d.descriptors);
    }
    void transaction(const Packet *end=nullptr,int flags=0){
        if(!token.seq)return;
        auto &p=end?*end:data.seq?data:token;
        Transaction t;
        t.first=token.seq;t.last=p.seq;t.tick=token.tick;t.owner=owner;
        t.span=quint32(qMin<u64>(UINT32_MAX,p.tick>=token.tick?p.tick-token.tick:0));
        t.token=token.pid;t.addr=token.addr;t.endpoint=token.ep+((token.ep && token.pid==In)?128:0);
        if(data.seq){t.data=data.pid;t.bytes=data.payloadSize();}
        if(end && end->handshake() && !end->bad())t.reply=end->pid;
        t.flags=flags|(data.original?Transaction::Sliced:0)|(p.inferred?Transaction::Inferred:0);
        if(barrier)t.flags|=Transaction::Barrier;
        barrier=false;
        if(t.endpoint && t.owner){
            auto &pipe=devices[t.addr].pipes[t.endpoint];
            if(pipe.begin==t.owner){pipe.observed=t.last;pipe.endTick=p.tick;}
        }
        report.transactions.append(t);
        token={};data={};owner=0;
    }
    void partial(int addr,int id,Pipe &pipe){
        if(!pipe.begin)return;
        report.record({pipe.begin,pipe.observed,pipe.length,addr,id,EventKind::Partial,
            pipe.endpoint.fn.label()+" · Bulk 未见结束短包",pipe.begin,
            pipe.startTick,pipe.endTick-pipe.startTick,pipe.waiting});
        pipe.begin=pipe.length=0;
    }
    void retire(int addr,Device &d,int iface=-1){
        for(auto i=d.pipes.begin();i!=d.pipes.end();++i){
            int id=i->endpoint.fn.iface;
            if(i->first && (iface<0 || id==iface || id<0)){
                partial(addr,i.key(),*i);
                auto row=i->summary(addr,i.key());
                row.summary+=" · 已结束";report.record(std::move(row));
            }
        }
        for(auto i=d.bot.begin();i!=d.bot.end();++i)
            if(iface<0 || i.key()==iface)i->interrupt(addr,last,report);
    }
    void complete(int addr,const Request &q){
        const auto dev=devices.constFind(addr);
        const auto fn=dev==devices.cend()?Function{}:dev->function(q.index&255);
        const auto code=requestCode(q,fn);
        QString title=code;
        if(code=="GET_DESCRIPTOR")title+=" 0x"+hex(q.value>>8,2);
        title+=QString(" · value %1 · index %2").arg(hex(q.value,4),hex(q.index,4));
        if(q.completed()){
            ++report.controls;
            commit(addr,q,fn,title);
        }else{
            ++report.failedControls;
            title.prepend(q.status()+" · ");
        }
        report.record({q.first,q.last,u64(q.body.size()),addr,0,EventKind::Control,title,q.first,
                       q.tokenTick,qMax(q.lastTick,q.tokenTick)-q.tokenTick,q.naks,code,q.status()});
    }
    void closeControls(Request::Outcome reason){
        const auto ended=control.drain(reason);
        for(auto it=ended.cbegin();it!=ended.cend();++it)complete(it.key(),it.value());
    }
    void commit(int addr,const Request &q,const Function &fn,QString &title){
        auto &d=devices[addr];
        int id=q.index&255;
        d.descriptors.observe(addr,token.speed,q,d.selected,d.alt.value(id));
        if(q.type==0x80 && q.request==6 && q.value==0x100 && q.body.size()>=18 &&
           q.body[0]==18 && q.body[1]==1){
            auto b=q.body.constData();
            auto identity=hex(qFromLittleEndian<quint16>(b+8),4)+":"+hex(qFromLittleEndian<quint16>(b+10),4);
            title+=" · "+identity;
        }else if(q.type==0x80 && q.request==6 && (q.value>>8)==2){
            Config c;
            if(c.parse(q.body)){
                int value=quint8(q.body[5]);
                if(d.configs.size()<8 || d.configs.contains(value)){
                    d.configs[value]=c;
                    title+=QString(" · %1 个端点描述符").arg(c.endpoints.size());
                }
            }
        }else if(q.type==0 && q.request==9 && !q.size && q.value<256 && !q.index){
            retire(addr,d);d.selected=q.value;d.select();
        }else if(q.type==1 && q.request==11 && !q.size && q.index<256 && q.value<256){
            retire(addr,d,id);d.alt[id]=q.value;d.select(id);
        }else if(q.type==2 && q.request==1 && !q.value && !q.size && q.index<256 && d.pipes.contains(id)){
            auto &pipe=d.pipes[id];
            partial(addr,id,pipe);pipe.expected=Data0;pipe.attempt={};
        }else if(fn.storage() && q.type==0x21 && q.request==255 && !q.value && !q.size && q.index<256){
            d.bot[id].interrupt(addr,q.last,report);
        }else if(q.type==0 && q.request==5 && !q.size && q.value<128 && !q.index && q.value!=addr){
            if(devices.contains(q.value)){
                auto &old=devices[q.value];retire(q.value,old);archive(old);
            }
            auto moved=devices.take(addr);
            moved.descriptors.address=q.value;
            devices.insert(q.value,std::move(moved));
        }
    }
    void flush(){
        if(!token.seq)return;
        int flags=0;
        if(token.ep && data.seq){
            auto &d=devices[token.addr];
            int id=token.ep+(token.pid==In?128:0);
            auto &pipe=d.pipes[id];
            if(pipe.endpoint.type==1){
                flags=Transaction::Iso;owner=token.seq;
                report.record({token.seq,data.seq,u64(data.payloadSize()),token.addr,id,EventKind::Data,
                    pipe.endpoint.fn.label()+" · ISO 服务数据",owner,token.tick,data.tick-token.tick,0,"ISO"});
                ++report.iso;pipe.bytes+=data.payloadSize();++pipe.packets;pipe.last=data.seq;
            }else if(!pipe.endpoint.type){
                flags=Transaction::Unknown;
                ++report.unknown;pipe.bytes+=data.payloadSize();++pipe.packets;pipe.last=data.seq;
            }else{
                ++report.unresolved;
                if(pipe.endpoint.tracked() && data.raw.size()<=1027)pipe.attempt=data;
                report.record({token.seq,data.seq,u64(data.payloadSize()),token.addr,id,EventKind::Unconfirmed,"未观察到握手"});
            }
        }else ++report.unresolved;
        transaction(nullptr,flags);
    }
    void accepted(const Packet &p,Device &d,int id,Pipe &pipe){
        const auto &ep=pipe.endpoint;
        const auto n=u64(data.payloadSize());
        if(ep.tracked()){
            if(pipe.attempt.seq && !pipe.attempt.original && !data.original &&
               pipe.attempt.pid==data.pid && pipe.attempt.raw==data.raw){
                ++report.retries;
                report.record({pipe.attempt.seq,p.seq,n,p.addr,id,EventKind::Retry,"同 PID 和载荷再次发送并获确认"});
            }
            pipe.attempt={};
            if(data.pid!=Data0 && data.pid!=Data1){
                ++report.unresolved;pipe.expected=-1;
                report.record({token.seq,p.seq,n,p.addr,id,EventKind::Unconfirmed,"意外 DATA PID"});
                return;
            }
            if(pipe.expected>=0 && pipe.expected!=data.pid){
                ++report.duplicates;
                report.record({token.seq,p.seq,n,p.addr,id,EventKind::Toggle,"疑似重复 · 预期 "+pidName(pipe.expected)+" 收到 "+pidName(data.pid)});
                return;
            }
            pipe.expected=data.pid==Data0?Data1:Data0;
        }
        ++report.accepted;report.bytes+=n;
        ++pipe.packets;pipe.bytes+=n;
        if(ep.fn.storage() && ep.type==2){
            auto &bot=d.bot[ep.fn.iface];
            bot.data(data,p.seq,report);
            if(!owner)owner=bot.owner();
        }else if(ep.type==2 || (ep.type==3 && ep.tracked())){
            if(!pipe.begin){pipe.begin=token.seq;pipe.startTick=token.tick;pipe.waiting=0;}
            pipe.endTick=p.tick;
            owner=pipe.begin;pipe.length+=n;pipe.observed=p.seq;
            // Full-sized bulk packets alone do not identify a host URB boundary.
            if(ep.type==3 || n<u64(ep.limit&2047)){
                report.record({pipe.begin,p.seq,pipe.length,p.addr,id,EventKind::Data,ep.fn.label()+
                    (ep.type==3?" · Interrupt":n?" · Bulk 短包结束":" · Bulk ZLP 结束"),owner,
                    pipe.startTick,p.tick-pipe.startTick,pipe.waiting});
                pipe.begin=pipe.length=0;
            }
        }
    }
    void packet(const Packet &p){
        last=p.seq;
        report.firstTick=qMin(report.firstTick,p.tick);
        report.lastTick=p.tick;
        if(p.bad()){
            ++report.errors;
            report.record({p.seq,p.seq,0,p.addr,p.ep,EventKind::ReceiveError,p.status()+" · 来源未定",0,p.tick});
            transaction(p.tokenSeq && p.tokenSeq==token.seq?&p:nullptr,Transaction::Broken);
            closeControls(Request::Outcome::Gap);
            barrier=true;
            for(auto it=devices.begin();it!=devices.end();++it){
                auto &d=it.value();
                for(auto i=d.pipes.begin();i!=d.pipes.end();++i){
                    partial(it.key(),i.key(),*i);i->expected=-1;i->attempt={};
                }
                if(!d.bot.isEmpty()){
                    for(auto &bot:d.bot)bot.interrupt(it.key(),p.seq,report);
                    d.bot.clear();
                }
            }
            return;
        }
        if(p.original)++report.truncated;
        if(p.ep==0){
            if(auto q=control.feed(p))complete(p.addr,*q);
        }
        if(p.tokenPid()){
            flush();
            token=p;++report.attempts;
            if(p.ep>0){
                auto &d=devices[p.addr];
                auto &pipe=d.pipes[p.ep+(p.pid==In?128:0)];
                const auto &ep=pipe.endpoint;
                owner=ep.fn.storage() && ep.type==2?d.bot[ep.fn.iface].owner():pipe.begin;
                if(!pipe.first)pipe.first=p.seq;
                pipe.last=p.seq;
            }else owner=control.owner(p.addr);
            return;
        }
        if(!token.seq || p.tokenSeq!=token.seq || p.addr!=token.addr || p.ep!=token.ep){
            flush();
            if(p.pid!=Sof)barrier=true;
            if(p.data() || p.handshake())++report.unknown;
            return;
        }
        if(p.data()){
            data=p;
            // Link a SETUP only once a decodable request actually exists.
            if(p.isSetup())owner=control.owner(p.addr);
            return;
        }
        if(!p.handshake()){flush();return;}
        if(p.inferred)++report.inferred;
        if(p.pid==Nak)++report.naks;
        if(p.pid==Stall){
            ++report.stalls;
            if(p.ep || !owner)report.record({token.seq,p.seq,0,p.addr,p.ep+(token.pid==In?128:0),EventKind::Stall,pidName(token.pid)+" · 端点暂停",0,token.tick,p.tick-token.tick});
        }
        if(p.pid==Nyet)++report.nyets;
        if(p.ep>0){
            auto &d=devices[p.addr];
            int id=p.ep+(token.pid==In?128:0);
            auto &pipe=d.pipes[id];
            pipe.last=p.seq;
            if(p.pid==Nak){
                ++pipe.naks;
                if(pipe.begin)++pipe.waiting;
                const auto &ep=pipe.endpoint;
                if(ep.type==2 && ep.fn.storage())d.bot[ep.fn.iface].nak();
            }
            if(p.pid==Stall){
                ++pipe.stalls;
                if(pipe.begin){pipe.observed=p.seq;pipe.endTick=p.tick;partial(p.addr,id,pipe);}
            }
            if(data.seq && (p.pid==Ack || (p.pid==Nyet && token.pid==Out)))
                accepted(p,d,id,pipe);
        }
        transaction(&p);
    }
    void cut(Request::Outcome outcome){
        closeControls(outcome);
        transaction(nullptr,Transaction::Broken);
        barrier=true;
        for(auto i=devices.begin();i!=devices.end();++i){retire(i.key(),i.value());archive(*i);}
        token={};data={};devices.clear();
    }
    void snapshot(TrafficReport &out) const{
        for(auto d=devices.cbegin();d!=devices.cend();++d){
            if(d->descriptors.first)out.devices.append(d->descriptors);
            for(auto it=d->pipes.cbegin();it!=d->pipes.cend();++it){
                out.endpoints.append(it->summary(d.key(),it.key()));
            }
        }
    }
};
Traffic::Traffic():state(new Impl){}
Traffic::~Traffic()=default;
void Traffic::accept(const Packet &p,u64 hz){state->report.hz=hz;state->packet(p);}
void Traffic::boundary(u64 seq,u64 tick,int kind){
    if(kind==3){state->flush();state->barrier=true;return;}
    if(kind==2){state->cut(Request::Outcome::Interrupted);return;}
    ++state->report.gaps;
    Observation gap{seq,seq,0,-1,-1,EventKind::Gap,kind==6?"时钟中断":"缺口或截断 · 已清空上下文",0,tick};
    state->report.record(gap);state->report.bus.append(gap);
    state->cut(Request::Outcome::Gap);
}
void Traffic::polling(const PollSummary &p,u64 hz){
    auto &r=state->report;
    r.hz=hz;r.summarizedNak+=p.pairs;
    r.firstTick=qMin(r.firstTick,p.first);r.lastTick=qMax(r.lastTick,p.last);
    bool ping=p.key&2048;
    auto us=[hz](u64 n){return QString::number(n*1e6/hz,'f',2);};
    auto label=QString("%1 → NAK ×%2 · 首 %3 µs · 末 %4 µs")
            .arg(ping?"PING":"IN").arg(p.pairs).arg(us(p.first),us(p.last));
    if(p.pairs>1)label+=QString(" · 间隔 %1–%2 µs").arg(us(p.shortest),us(p.longest));
    r.record({0,0,0,int(p.key&127),int((p.key>>7)&15)|(ping?0:128),EventKind::Poll,
              label+" · 无逐包时刻",0,p.first,p.last-p.first,p.pairs});
}
void Traffic::busInterval(const BusInterval &b){
    auto &r=state->report;
    r.busEnd=qMax(r.busEnd,qMax(b.first,b.last));
    auto name=QStringList{"","Reset","Suspend","Resume","HS 盲区"}.value(b.kind);
    if(b.flags&BusInterval::Candidate)name+=" 候选";
    if(b.flags&(BusInterval::Cut|BusInterval::Open|BusInterval::Left))name+=" · 不完整";
    if(b.flags&BusInterval::Estimate)name+=" · 估计";
    r.bus.append({0,0,0,-1,-1,EventKind::Bus,name,0,b.first,qMax(b.first,b.last)-b.first});
    // BUS1 arrives independently of DMA. A candidate interval is evidence
    // for the timeline, never an ordered reset or a packet-stream barrier.
}
void Traffic::finish(){
    state->closeControls(Request::Outcome::Incomplete);
    state->flush();
    for(auto i=state->devices.begin();i!=state->devices.end();++i){
        for(auto &bot:i->bot)bot.interrupt(i.key(),state->last,state->report);
        for(auto p=i->pipes.begin();p!=i->pipes.end();++p)state->partial(i.key(),p.key(),*p);
    }
}
void Traffic::checkpoint(){
    auto out=std::make_shared<TrafficReport>(state->report);
    state->snapshot(*out);
    std::atomic_store(&published,TrafficSnapshot(out));
}
void Traffic::failed() noexcept{std::atomic_store(&published,TrafficSnapshot{});}
}
