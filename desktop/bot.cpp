#include "bot.h"
#include <QtEndian>

namespace uba {
struct Operation {QString code,label;};
static Operation operationInfo(int op){
    switch(op){
    case 0:return {"TEST_UNIT_READY","TEST UNIT READY"};
    case 3:return {"REQUEST_SENSE","REQUEST SENSE"};
    case 0x12:return {"INQUIRY","INQUIRY"};
    case 0x1a:return {"MODE_SENSE6","MODE SENSE(6)"};
    case 0x1b:return {"START_STOP_UNIT","START STOP UNIT"};
    case 0x1e:return {"PREVENT_ALLOW_MEDIUM_REMOVAL","PREVENT ALLOW MEDIUM REMOVAL"};
    case 0x25:return {"READ_CAPACITY10","READ CAPACITY(10)"};
    case 0x28:return {"READ10","READ(10)"};
    case 0x2a:return {"WRITE10","WRITE(10)"};
    case 0x35:return {"SYNCHRONIZE_CACHE","SYNCHRONIZE CACHE"};
    default:return {"SCSI_0X"+hex(op,2),"SCSI 0x"+hex(op,2)};
    }
}
void Bot::interrupt(int addr,u64 last,TrafficReport &r){
    if(start){
        r.record({start,last,moved,addr,-1,EventKind::Partial,command+" · 未见完整 CSW",start,tick,r.lastTick-tick,naks});
        ++r.unresolved;
    }
    *this={};
}
void Bot::data(const Packet &p,u64 last,TrafficReport &r){
    const bool in=p.token==In;
    const int n=p.payloadSize(),ep=p.ep+(in?128:0);
    if(p.original){interrupt(p.addr,last,r);return;}
    const auto b=reinterpret_cast<const unsigned char*>(p.raw.constData()+1);
    if(!start){
        if(in || n!=31 || memcmp(b,"USBC",4) || (b[12]&127) || b[13]>15 || !b[14] || b[14]>16)return;
        start=p.seq;tick=p.tick;tag=qFromLittleEndian<u32>(b+4);expected=qFromLittleEndian<u32>(b+8);
        input=b[12]&128;operation=b[15];lun=b[13];out=ep;
        command=operationInfo(operation).label+QString(" · LUN %1 · Tag %2").arg(b[13]).arg(hex(tag,8));
        if((operation==0x28 || operation==0x2a) && b[14]>=10)
            command+=QString(" · LBA %1 × %2").arg(qFromBigEndian<u32>(b+17)).arg(qFromBigEndian<quint16>(b+22));
        return;
    }
    // An IN payload can legitimately start with USBS. If it fills the
    // advertised data phase exactly it is not the following status wrapper.
    if(in && n==13 && !memcmp(b,"USBS",4) && (!input || moved+13!=expected)){
        const u32 residue=qFromLittleEndian<u32>(b+8);
        const auto status=b[12];
        const bool valid=qFromLittleEndian<u32>(b+4)==tag && status<=2 && moved<=expected &&
                         (status==2 || (residue<=expected && expected-residue<=moved &&
                                        (!input || expected-residue==moved)));
        auto result=QString(" · %1 · 残留 %2 B").arg(status==0?"成功":status==1?"命令失败":"阶段错误").arg(residue);
        if(!valid)result=" · CSW 标签、状态或长度不符";
        if(valid && !status && operation==3 && sense.size()>=14 &&
           (quint8(sense[0])&0x7e)==0x70){
            int key=quint8(sense[2])&15,asc=quint8(sense[12]),ascq=quint8(sense[13]);
            auto reason=" · "+hex(key,2)+"/"+hex(asc,2)+"/"+hex(ascq,2);
            if(!ascq && key==7 && asc==0x27)reason+=" 写保护";
            if(!ascq && key==5 && asc==0x21)reason+=" LBA 越界";
            if(key==6)reason+=" Unit Attention";
            result+=reason;
            if(previousFailure && previousLun==lun && key){
                auto index=r.transferAt(previousFailure);
                if(index>=0)r.events.amend(index,[&](Observation &row){
                    row.summary+=reason+QString(" (#%1)").arg(start);
                });
            }
        }
        if(valid){++r.commands;if(status)++r.failedCommands;}
        else ++r.unresolved;
        const auto code=operationInfo(operation).code;
        r.record({start,p.seq,moved,p.addr,expected?(input?ep:out):-1,valid?EventKind::Scsi:EventKind::Partial,command+result,start,
                  tick,p.tick-tick,naks,code,!valid?"INVALID":status==0?"OK":status==1?"FAILED":"PHASE_ERROR"});
        Bot next;
        if(valid && status==1){next.previousFailure=start;next.previousLun=lun;}
        *this=std::move(next);return;
    }
    if(in!=input || moved+n>expected){
        interrupt(p.addr,last,r);
        return;
    }
    if(operation==3 && input && sense.size()<18)
        sense.append(p.raw.constData()+1,qMin(n,18-sense.size()));
    moved+=n;
}
}
