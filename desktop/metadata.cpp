#include "metadata.h"
#include "hardware.h"
#include <algorithm>

namespace uba {
bool readMetadata(Stats &s,u64 seq,u64 tick,u64 expected,const QByteArray &body){
    auto fields=body.split(' ');
    const auto tag=fields.takeFirst();
    if(tag!="WATCH" && tag!="NOTE" && tag!="WINDOW" && tag!="RECFG" &&
       tag!="COUNTS" && tag!="STAT" && tag!="OMIT" && tag!="BUS")return false;
    require((s.version==2 || tag=="BUS") && seq==expected,"事件记录序号不连续");
    QVector<u64> v;
    for(const auto &x:fields){
        bool ok;
        auto n=x.toULongLong(&ok);
        require(ok && std::all_of(x.begin(),x.end(),[](char c){return c>='0' && c<='9';}),"无效事件字段");
        v<<n;
    }
    constexpr u64 limit=1ULL<<48;
    if(tag=="BUS"){
        require(v.size()==UBA_FIELDS_BUS && v[0]>=1 && v[0]<=4 && v[1]<=v[2] &&
                v[2]==tick && tick<limit && v[3]<32 && (v[3]&3)!=3 &&
                (v[0]!=4 || !(v[3]&~2ull)),"总线事件字段无效");
        BusInterval row{int(v[0]),int(v[3]),v[1],v[2],0};
        auto &pending=s.pendingBus;
        if(row.flags&BusInterval::Open){
            require(!pending.kind,"总线事件起点重复");
            pending=row;
            return true;
        }
        if(row.kind==BusInterval::Blind)s.blindTicks+=row.last-row.first;
        else{
            require(pending.kind==row.kind && pending.first==row.first &&
                    pending.last<=row.last && !(pending.flags&~(row.flags|BusInterval::Open)),
                    "总线事件没有匹配的起点");
            row.qualified=pending.last;
            pending={};
        }
        ++s.busCounts[row.kind];++s.busTotal;
        if(s.intervals.size()==512)s.intervals.removeFirst();
        s.intervals.append(row);
    }else if(tag=="WATCH" || tag=="NOTE"){
        require(v.size()==(tag=="WATCH"?UBA_FIELDS_WATCH:UBA_FIELDS_NOTE) && !(v[0]&~0x71full)
                && (v[0]&31)>0 && (v[0]&31)<=UBA_EVENT_COUNT && v[1]<limit && v[2]<seq,"无效事件标记");
        if(tag=="NOTE"){
            require(s.watchNote.isEmpty(),"重复事件标注");
            s.watchNote=QString::fromLatin1(body);
        }else{
            require(!s.triggerRule,"重复触发");
            s.watchCause=u32(v[0]);s.triggerRule=1+((v[0]>>8)&3);
            s.triggerTick=v[1];s.triggerSeq=v[2];
        }
    }else if(tag=="RECFG"){
        require(v.size()==UBA_FIELDS_RECFG && v[0]<=UINT32_MAX && v[1]<limit && v[2]<=UINT32_MAX,
                "无效配置更新记录");
        s.hasUpdates=true;
    }else if(tag=="COUNTS"){
        require(s.counterInfo.isEmpty() && v.size()==UBA_FIELDS_COUNTS && v.last()<limit &&
                std::all_of(v.cbegin(),v.cend()-1,[](u64 n){return n<=UINT32_MAX;}),"重复或无效的计数记录");
        s.counterInfo=QString::fromLatin1(body);
    }else if(tag=="WINDOW"){
        require(!s.hasWindow && !s.hasOmit && !s.statsRows && !s.packets && !s.filtered &&
                v.size()==UBA_FIELDS_WINDOW && v[2]<=1 && qMax(v[1],v[3])<limit,"重复或无效的窗口记录");
        s.hasWindow=true;s.skipped=v[0];s.clipped=v[2]!=0;
    }else if(tag=="STAT"){
        require(!s.hasWindow && (v.size()==UBA_FIELDS_STAT || v.size()==UBA_FIELDS_STAT+4) &&
                v[0]<=4096,"无效端点统计");
        if(v.size()>UBA_FIELDS_STAT){
            require(v[0]<4096 && v[21]<=1023 && (s.monitorKey<0 ||
                   (v[0]==u64(s.monitorKey) && v[21]==u64(s.periodUf))),"无效或冲突的监视管道");
            s.monitorKey=int(v[0]);s.periodUf=int(v[21]);
        }else if(v[0]<4096)s.unmonitored.set(size_t(v[0]));
        s.statsRows++;s.lastStat=QString::fromLatin1(body);
        if(s.recent.size()==256)s.recent.removeFirst();
        s.recent.append(Stats::Snapshot{tick,v});
    }else{
        require(!s.hasOmit && !s.hasWindow && !s.packets && !s.filtered &&
                v.size()==UBA_FIELDS_OMIT && v[1]<limit,"重复或无效的省略计数");
        s.hasOmit=true;s.statsPackets=v[0];
    }
    return true;
}
void validateMetadata(const Stats &s,const CapturePolicy &p){
    require(p.extended() || (!s.hasUpdates && s.counterInfo.isEmpty() && s.watchNote.isEmpty() &&
                             !s.watchCause),"板端返回未请求的事件元数据");
    require(!s.hasWindow || p.buffered(),"未请求预触发窗口");
    require(!s.statsRows || p.statistics(),"未请求端点统计");
    require(p.monitorPipe()<0 || !s.unmonitored.test(size_t(p.monitorPipe())),"监视管道缺少扩展统计");
    require(s.monitorKey<0 || p.allowsMonitor(s.monitorKey,s.periodUf),"监视管道与请求不符");
    require(p.statisticsOnly()?(!s.packets && !s.filtered):!s.hasOmit,"只统计模式与归档不符");
    if(s.last){
        require(s.hasOmit==p.statisticsOnly(),"缺少省略计数");
        require(s.hasWindow==p.buffered(),"缺少预触发窗口记录");
        require(s.counterInfo.isEmpty()!=p.extended(),"缺少事件计数");
    }
}
}
