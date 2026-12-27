#include "preview.h"
#include "analysis.h"
#include <QJsonArray>
#include <QSet>

namespace uba {
namespace {
u64 recordBytes(const Packet &p){return 24+((p.raw.size()+7)&~7);}
struct Estimate final : PacketSink {
    const CapturePolicy &policy;
    const std::bitset<128> inAddresses,pingAddresses;
    u64 epoch=0,seq=0;
    u64 period,raw=0,estimated=0,packed=0,summed=0,sof=0,sliced=0,spanPairs=0;
    u64 hits[4]={};
    bool idle=false,locked=false,split=false;
    int phase=0,frame=-1;
    u64 sofTick=0;
    Packet token;
    bool poll=false;
    unsigned candidates=0;
    QSet<int> keys;

    explicit Estimate(const CapturePolicy &p):policy(p),inAddresses(p.polls().addresses(false)),
        pingAddresses(p.polls().addresses(true)),period(p.polls().epochTicks()){}
    void flush(){
        if(!idle && spanPairs==1){++packed;estimated+=32;}
        else if(idle || spanPairs){
            estimated+=64+UBA_POLL_BYTES*keys.size();
            summed+=spanPairs;
        }
        idle=false;keys.clear();spanPairs=0;
    }
    void reset(){locked=false;frame=-1;}
    void fence(){
        flush();reset();split=false;
        if(token.seq){estimated+=recordBytes(token);token={};}
    }
    bool regular(const Packet &p){
        const bool fs=p.speed==1;
        const int step=fs?UBA_FS_SOF:UBA_HS_SOF,tol=fs?64:32;
        bool ok=frame>=0 && p.tick>=sofTick+step-tol && p.tick<=sofTick+step+tol;
        bool next=p.frame==((frame+1)&2047);
        bool aligned=(fs || phase==7)?next:p.frame==frame;
        frame=p.frame;sofTick=p.tick;
        if(ok && !locked && next){phase=0;locked=true;}
        else if(ok && locked && aligned){phase=(phase+1)&7;return true;}
        else locked=false;
        return false;
    }
    bool arm(const Packet &p){
        poll=(p.pid==In && inAddresses.test(p.addr)) ||
             (p.speed==2 && p.pid==Ping && pingAddresses.test(p.addr));
        candidates=0;
        using Direction=DataRule::Direction;
        for(int i=0;i<policy.rules().size();++i){
            const auto &r=policy.rules()[i];
            const bool dir=r.direction==Direction::Setup ? p.pid==Setup && !p.ep :
                (p.pid==In && (r.direction==Direction::In || r.direction==Direction::Both)) ||
                (p.pid==Out && (r.direction==Direction::Out || r.direction==Direction::Both));
            if(dir && (r.endpoints&(1u<<p.ep)) && (!r.address || int(r.address)==p.addr) &&
               (r.action!=DataRule::Action::Slice || (p.addr && p.ep)))candidates|=1u<<i;
        }
        return poll || candidates;
    }
    bool slice(const Packet &p){
        if(!p.data() || p.payloadSize()>1024)return false;
        const int pid=p.pid==Data0?0:p.pid==Data1?1:p.pid==Data2?2:3;
        for(int i=0;i<policy.rules().size();++i)if(candidates&(1u<<i)){
            const auto &r=policy.rules()[i];
            if(!(r.pids&(1u<<pid)) || p.payloadSize()<int(r.minBytes) ||
               p.payloadSize()>int(r.maxBytes))continue;
            int at=int(r.offset);
            bool match=true;
            for(u32 mask=r.mask,val=r.value;mask;mask>>=8,val>>=8,++at)
                if(at>=p.payloadSize() || ((unsigned(p.raw.at(at+1))^val)&mask&255)){match=false;break;}
            if(match){++hits[i];return r.action==DataRule::Action::Slice;}
        }
        return false;
    }
    void response(const Packet &p){
        const u64 dt=p.tick-token.tick;
        bool timely=p.speed==1 ? dt>=UBA_FS_TOK_MIN && dt<=UBA_FS_TOK_MAX :
                                  dt>=UBA_HS_TOK_MIN && dt<=UBA_HS_TOK_MAX;
        if(!p.bad() && timely && poll && p.pid==Nak){
            int key=token.addr|(token.ep<<7)|((token.pid==Ping)<<11);
            if(policy.summaryMs() && token.addr && token.ep &&
                    (keys.size()<UBA_POLL_SLOTS || keys.contains(key))){
                keys.insert(key);++spanPairs;
            }else{flush();++packed;estimated+=32;}
        }else{
            flush();
            if(!p.bad() && timely && slice(p)){++sliced;estimated+=64;}
            else{reset();estimated+=recordBytes(token)+recordBytes(p);}
        }
        token={};
    }
    void boundary(u64,u64,int) override {fence();}
    void metadata(u64,u64,const QByteArray &body) override {
        // BUS opens and closes break continuity. Delayed notes do not.
        if(body.startsWith("BUS "))fence();
    }
    void accept(const Packet &p,u64) override {
        if(p.tick/period!=epoch || seq+1!=p.seq)fence();
        epoch=p.tick/period;seq=p.seq;
        raw+=recordBytes(p);
        const bool blocked=split;
        split=p.pid==Split;
        if(token.seq){response(p);return;}
        if(!blocked && !p.bad() && p.tokenPid() && arm(p)){token=p;return;}
        if(p.bad())reset();
        if(policy.foldsSof() && p.pid==Sof && !p.bad() && regular(p)){++sof;idle=true;return;}
        flush();estimated+=recordBytes(p);
    }
};
}
QJsonObject previewPolicy(const Session &session,const Stats &stats,const CapturePolicy &policy,
                          const std::atomic<bool> *cancel){
    require(policy.mode()==CapturePolicy::Mode::Filter,"需要选择硬件策略");
    require(stats.version==1 && stats.last && stats.packets && stats.hz==60000000 &&
            (stats.speedMask==2 || stats.speedMask==4),"请先打开一份完整的 FS 或 HS RAW 归档");
    require(!policy.statisticsOnly(),"仅统计模式不输出原始包，无法预演记录大小");
    Estimate e(policy);
    QVector<Boundary> markers;
    for(int i=0;i<session.pages();++i){
        if(cancel && *cancel)return {};
        const auto packets=session.readPage(i,&markers);
        dispatchBatch(e,packets,markers,stats.hz);
    }
    e.fence();
    QJsonArray counts;
    for(auto h:e.hits)counts.append(double(h));
    return {{"rawBytes",double(e.raw)},{"estimatedBytes",double(e.estimated)},
            {"summaryPairs",double(e.summed)},{"packedPairs",double(e.packed)},
            {"sof",double(e.sof)},{"sliced",double(e.sliced)},{"ruleHits",counts},
            {"speed",stats.speedMask==2?"FS":"HS"},{"gaps",double(stats.gaps)}};
}
QString previewText(const QJsonObject &o){
    if(o.contains("error"))return o["error"].toString();
    if(o.isEmpty())return {};
    auto n=[&](QString key){return QString::number(o[key].toDouble(),'f',0);};
    QStringList hits;
    for(const auto &v:o["ruleHits"].toArray())hits<<QString::number(v.toDouble(),'f',0);
    return QString("%1 · 记录约 %2 → %3 KiB（%4%）   稳定 SOF %5   汇总 NAK %6 对   无损 %7 对   截短 %8 包\n"
                   "规则命中 %9   原始缺口 %10   仅估算包记录，未计 LPM 合并、块头、元数据及触发窗口。")
        .arg(o["speed"].toString()).arg(o["rawBytes"].toDouble()/1024,0,'f',1)
        .arg(o["estimatedBytes"].toDouble()/1024,0,'f',1)
        .arg(100*(o["estimatedBytes"].toDouble()/o["rawBytes"].toDouble()-1),0,'f',1)
        .arg(n("sof"),n("summaryPairs"),n("packedPairs"),n("sliced"),hits.join(" / "),n("gaps"));
}
}
