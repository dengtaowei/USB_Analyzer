#include "hardware.h"
#include "protocol.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QtEndian>
#include <cmath>
#include <QFile>
#include <QVariant>

namespace uba {
void CapturePolicy::setFullSpeed(bool enabled){
    require(!enabled || period<=0 || !(period%8),"FS 的周期必须是完整帧，period_uf 应为 8 的倍数");
    fs=enabled;
}
namespace {
u32 number(QJsonObject &obj,const QString &key,u32 fallback,u32 hi,u32 lo=0){
    auto x=obj.take(key);
    if(x.isUndefined())return fallback;
    double v=x.toDouble(-1);
    require(v>=lo && v<=hi && std::floor(v)==v,QString("%1 应为 %2 至 %3 的整数").arg(key).arg(lo).arg(hi));
    return u32(v);
}
bool boolean(QJsonObject &o,const QString &key){
    auto x=o.take(key);
    require(x.isUndefined() || x.isBool(),key+" 需要布尔值");
    return x.toBool();
}
int choice(QJsonObject &o,const QString &key,const QStringList &names,int fallback){
    auto x=o.take(key);
    int i=x.isUndefined()?fallback:names.indexOf(x.toString());
    require(i>=0,"无效选项 "+key);
    return i;
}
u32 actions(QJsonValue x,u32 fallback){
    if(x.isUndefined())return fallback;
    require(x.isArray(),"动作必须为列表");
    u32 a=0;
    for(auto v:x.toArray()){
        int n=QStringList{"mark","trigger","pulse"}.indexOf(v.toString());
        require(n>=0,"动作可选 mark、trigger、pulse");
        a|=1u<<n;
    }
    return a;
}
bool encodeStep(QJsonObject s,int i,int count,u32 opts,char *dst){
    static const auto events=[]{
        QFile f(":/ui/events.json");
        require(f.open(QIODevice::ReadOnly),"无法读取事件目录");
        return QJsonDocument::fromJson(f.readAll()).array().toVariantList();
    }();
    const int code=events.indexOf(s.take("event").toString());
    require(code>0,"缺少有效事件");
    u32 dir=choice(s,"direction",{"any","in","out","setup","ping"},0);
    u32 a=actions(s.take("actions"),i==count?2:0),b=actions(s.take("on_timeout"),0);
    if(code==UBA_EV_SILENCE){require(!b,"静默事件使用 actions");b=a;a=0;}
    require(!((a|b)&4) || (opts&4),"未开启外部脉冲输出");
    require(code!=UBA_EV_GPIO || (opts&1),"未开启外部输入");
    u32 key=code|(a<<5)|(dir<<21);
    if(s.contains("address"))key|=0x8000|(number(s,"address",0,127)<<8);
    if(s.contains("endpoint"))key|=0x100000|(number(s,"endpoint",0,15)<<16);
    if(s.contains("pid"))key|=0x10000000|(number(s,"pid",0,15)<<24);
    if(code==UBA_EV_TOGGLE || code==UBA_EV_RETRY)require((dir==1 || dir==2) && (key&0x8000) && (key&0xf0000),
                                   "需指定 Bulk 或中断端点、地址与方向");
    if((1u<<code)&UBA_BUS_EVENTS)
        require(!(key&0xffff00),"总线事件无端点");
    if(boolean(s,"consecutive"))key|=1u<<29;
    if(choice(s,"combine",{"all","any"},0))key|=1u<<30;
    u32 times=number(s,"times",1,65535,1),dest=number(s,"next",i<count?i+1:1,count,1);
    u32 fail=number(s,"timeout_next",1,count,1);
    u32 lo=number(s,"min_payload",0,1024),hi=number(s,"max_payload",1024,1024);
    require(code!=UBA_EV_SETUP || (lo<=8 && hi>=8),
            QString("S%1 的 SETUP 载荷固定为 8 B，长度区间必须包含 8。匹配请求长度请设置 wLength").arg(i));
    u32 min=number(s,"min_ticks",0,UINT32_MAX),max=number(s,"max_ticks",0,UINT32_MAX);
    u32 timeout=number(s,"timeout_ticks",0,UINT32_MAX);
    require(lo<=hi && (!max || min<=max) && (!b || timeout) &&
            (code!=UBA_EV_SILENCE || (timeout && times==1 && !min && !max)),"检查时间窗口、静默时限和长度");
    u32 words[UBA_STEP_WORDS]={key,times|((dest-1)<<16)|((fail-1)<<18)|(b<<20),lo|(hi<<11),min,max,timeout};
    auto windows=s.take("windows");
    auto w=windows.toArray();
    require((windows.isUndefined() || windows.isArray()) && w.size()<=2 &&
            (!(key>>30) || w.size()==2),"最多两个窗口，any 需要两个");
    if(!w.isEmpty() || lo || hi!=1024)
        require((1u<<code)&UBA_PAYLOAD_EVENTS,"载荷条件需要数据事件");
    for(int j=0;j<w.size();j++){
        auto p=w.at(j).toObject();
        u32 off=number(p,"offset",0,1023),v=number(p,"value",0,UINT32_MAX),m=number(p,"mask",0,UINT32_MAX);
        words[6]|=off<<(10*j);
        if(boolean(p,"not"))words[6]|=1u<<(20+j);
        u32 bytes=0;for(u32 t=m;t;t>>=8)++bytes;
        require(p.isEmpty() && m && !(v&~m) && off+bytes<=(code==UBA_EV_SETUP?qMin(hi,8u):hi),"无效比较窗口");
        words[7+2*j]=v;words[8+2*j]=m;
    }
    require(s.isEmpty(),"未知事件字段 "+s.keys().join(", "));
    for(int j=0;j<UBA_STEP_WORDS;j++)qToLittleEndian(words[j],dst+j*4);
    return (a|b)&2;
}
DataRule parseRule(QJsonObject rule){
    const int action=QStringList{"keep","slice","trigger"}.indexOf(rule.take("action").toString())+1;
    auto d=rule.take("direction");
    int dir=QStringList{"in","out","both","setup"}.indexOf(d.isUndefined()?"both":d.toString())+1;
    require(action && dir,"需要有效的 action 和 direction");
    const bool setup=dir==4;
    auto endpoints=rule.take("endpoints"),ids=rule.take("pids");
    u32 ep=0,pids=0;
    if(endpoints.isUndefined() && setup)ep=1;
    for(auto e:endpoints.toArray()){
        int n=e.toInt(-1);
        require(n>=0 && n<=15,"端点范围为 0 至 15");
        ep|=1u<<n;
    }
    if(ids.isUndefined())pids=setup?1:15;
    for(auto x:ids.toArray()){
        int n=QStringList{"DATA0","DATA1","DATA2","MDATA"}.indexOf(x.toString());
        require(n>=0,"无效的 DATA PID");
        pids|=1u<<n;
    }
    require(ep,"请填写至少一个端点（endpoints），范围为 0 至 15");
    require(pids,"pids 必须是非空列表，使用默认 PID 请省略此字段");
    auto address=number(rule,"address",0,127);
    auto lo=number(rule,"min_payload",setup?8:action==2?64:0,1024);
    auto hi=number(rule,"max_payload",setup?8:1024,1024);
    auto offset=number(rule,"offset",0,1023);
    auto mask=number(rule,"mask",0,0xffffffffu),value=number(rule,"value",0,0xffffffffu);
    require(rule.isEmpty(),"未知规则字段 "+rule.keys().join(", "));
    require(lo<=hi,"最小长度超过最大长度");
    require(!setup || (ep==1 && pids==1 && lo==8 && hi==8),"SETUP 只允许 EP0 和 8 B DATA0");
    require(action!=2 || (!(ep&1) && lo>=64),"截短必须为非零端点且载荷至少 64 B");
    u32 bytes=0;
    for(auto v=mask;v;v>>=8)++bytes;
    require(!(value&~mask) && (mask || !offset) && offset+bytes<=hi,"掩码、匹配值或载荷偏移无效");
    return {DataRule::Action(action),DataRule::Direction(dir),ep,pids,address,lo,hi,offset,mask,value};
}
// Only the hardware encoder knows the FILTER register layout.
void encodeRule(const DataRule &r,char *dst){
    const u32 direction=r.direction==DataRule::Direction::Setup?0x80000000u:u32(r.direction)<<23;
    qToLittleEndian(r.endpoints|(r.address<<16)|direction|(r.pids<<25)|(u32(r.action)<<29),dst);
    qToLittleEndian(r.minBytes|(r.maxBytes<<11)|(r.offset<<22),dst+4);
    qToLittleEndian(r.value,dst+8);
    qToLittleEndian(r.mask,dst+12);
}
u32 encodeControl(const CapturePolicy &p){
    const auto &poll=p.polls();
    const u32 period=poll.summaryMs==10?1:poll.summaryMs==100?2:poll.summaryMs?3:0;
    return u32(p.foldsSof())|(u32(p.foldsLpm())<<1)|(u32(poll.in)<<2)|(u32(poll.ping)<<3)|
           (u32(poll.address)<<4)|(period<<UBA_POLL_SHIFT);
}
}

CapturePolicy CapturePolicy::fromJson(const QString &json){
    const auto doc=QJsonDocument::fromJson(json.toUtf8());
    require(doc.isObject(),"硬件策略应为 JSON 对象");
    auto obj=doc.object();
    CapturePolicy p;
    p.kind=Mode::Filter;
    p.sof=boolean(obj,"sof");p.lpm=boolean(obj,"lpm");
    p.poll.in=boolean(obj,"in_nak");p.poll.ping=boolean(obj,"ping_nak");
    p.poll.address=int(number(obj,"poll_address",0,127));
    const auto ms=int(number(obj,"nak_summary_ms",0,1000));
    require(!ms || (p.packsNak() && (ms==10 || ms==100 || ms==1000)),
            "轮询汇总需要 IN 或 PING 压缩，周期可选 10、100、1000 ms");
    p.poll.summaryMs=ms;
    const auto list=obj.take("rules");
    require(list.isUndefined() || list.isArray(),"rules 应为数组");
    const auto rules=list.toArray();
    require(rules.size()<=4,"最多允许四条规则");
    const bool enabled=p.folds() || p.packsNak() || !rules.isEmpty();
    auto post=number(obj,"post_ms",0xffffffffu,43200000);
    p.bank=QByteArray(4*UBA_FILTER_WORDS,0);
    qToLittleEndian(encodeControl(p),p.bank.data());
    qToLittleEndian(post,p.bank.data()+4);
    for(int i=0;i<rules.size();++i){
        const auto r=parseRule(rules.at(i).toObject());
        p.dataRules.append(r);
        encodeRule(r,p.bank.data()+8+16*i);
        if(r.action==DataRule::Action::Slice)p.cut=true;
        if(r.action==DataRule::Action::Trigger)p.armed|=1<<i;
    }
    if(!obj.isEmpty()){
        auto steps=obj.take("steps"),gpio=obj.take("gpio");
        require((steps.isUndefined() || steps.isArray()) && steps.toArray().size()<=UBA_STEPS &&
                (gpio.isUndefined() || gpio.isObject()),"steps 最多四步，gpio 应为对象");
        auto g=gpio.toObject();
        int input=choice(g,"input",{"off","rising","falling"},0);
        int output=choice(g,"output",{"off","high","low"},0);
        u32 width=number(g,"width_ticks",60,UINT32_MAX,1);
        u32 pre=number(obj,"pre_ms",UINT32_MAX,43200000),period=number(obj,"stats_ms",0,43200000);
        require(!period || !p.summaryMs(),"轮询汇总无法恢复统计窗口内每次轮询，请选择无损压缩");
        p.stats=period!=0;p.only=boolean(obj,"stats_only");p.window=pre!=UINT32_MAX;
        u32 opts=(input?input*2-1:0)|(output?(output*2-1)*4:0)|(p.only?256:0);
        if(obj.contains("monitor")){
            auto m=obj.take("monitor").toObject();
            auto dir=choice(m,"direction",{"out","in"},-1);
            auto addr=number(m,"address",0,127),ep=number(m,"endpoint",0,15);
            auto uf=number(m,"period_uf",1024,1023);
            require(period && addr && ep && dir>=0 && uf<1024 && m.isEmpty(),"监视管道需要地址、非零端点、方向、period_uf 与 stats_ms");
            p.monitor=int(addr|ep<<7|u32(dir)<<11);p.period=int(uf);
            opts|=0x80000000u | ((addr|ep<<7|u32(dir)<<11)<<9) | uf<<21;
        }
        require(g.isEmpty(),"未知 GPIO 字段 "+g.keys().join(", "));
        require(!period || period>=10,"统计周期 stats_ms 为 0（关闭）或 10 至 43200000 ms");
        require(!period || !p.window,"预触发窗口（pre_ms）与周期统计（stats_ms）不能同时启用，请选择流式采集或关闭统计");
        require(!p.only || period,"仅统计模式需要启用统计周期（stats_ms）");
        require(!p.only || !p.armed,"仅统计模式不能使用 DATA 规则触发");
        require(obj.isEmpty(),"未知硬件字段 "+obj.keys().join(", "));
        p.bank.append(QByteArray(4*UBA_EXT_WORDS,0));
        char *dst=p.bank.data()+4*UBA_FILTER_WORDS;
        qToLittleEndian(pre,dst);qToLittleEndian(period,dst+4);
        qToLittleEndian(opts,dst+8);qToLittleEndian(width,dst+12);
        auto list=steps.toArray();
        for(int i=0;i<list.size();i++)
            p.watch|=encodeStep(list.at(i).toObject(),i+1,list.size(),opts,dst+4*(UBA_OPTIONS_WORDS+UBA_STEP_WORDS*i));
        require(!(p.armed && p.watch) && (!p.window || p.triggers()),"请选择一个触发源，预触发窗口需要触发动作");
        require(enabled || !list.isEmpty() || period,"请指定采集条件");
    }else require(enabled,"请启用压缩选项或添加规则");
    require(p.triggers() || post==0xffffffffu,"post_ms 需要 trigger 规则");
    return p;
}
}
