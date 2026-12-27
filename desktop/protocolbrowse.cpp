#include "protocolquery.h"
#include <algorithm>

namespace uba {
namespace {
QString direction(int ep){
    if(ep<0)return "—";
    if(!(ep&15))return "EP0";
    return QString("EP%1 %2").arg(ep&15).arg(ep&128?"IN":"OUT");
}
bool matchesCategory(const Observation &row,Category category){
    switch(category){
    case Category::All:return true;
    case Category::Endpoints:return row.kind==EventKind::Endpoint;
    case Category::Controls:return row.kind==EventKind::Control;
    case Category::Scsi:return row.kind==EventKind::Scsi;
    case Category::Data:return row.kind==EventKind::Data;
    case Category::Problems:return row.abnormal();
    }
    return false;
}
}
QStringList displayFields(const Observation &e){
    return {e.label(),e.address<0?"—":QString::number(e.address),direction(e.endpoint),
            e.first?QString::number(e.first):"—",e.last?QString::number(e.last):"—",QString::number(e.bytes),e.summary};
}
ProtocolPages::ProtocolPages(TrafficSnapshot snapshot,BrowseOptions options,Cancel cancelled)
    :report(std::move(snapshot)),opt(std::move(options)){
    const auto &tx=report->transactions;
    if(!opt.filtered()){
        count=opt.transactions?tx.size():report->endpoints.size()+report->events.size();
        return;
    }
    const int stop=opt.transactions?tx.blocks():report->events.blocks();
    // Block -1 is the live endpoint summary before the event rows.
    for(int b=opt.transactions?tx.firstBlock(opt.bounds.first):-1;b<stop && !cancelled();++b){
        if(opt.transactions && !tx.overlaps(b,opt.bounds.first,opt.bounds.last))break;
        const auto n=read(b,0,0,nullptr);
        if(n){count+=n;matches.append({b,count});}
    }
}
int ProtocolPages::read(int id,int skip,int limit,QVector<Observation> *out)const{
    int count=0;
    auto accept=[&](const Observation &e){
        if(!opt.text.isEmpty() && !displayFields(e).join(' ').contains(opt.text,Qt::CaseInsensitive))return;
        if(count++>=skip && out)out->append(e);
    };
    if(opt.transactions){
        for(const auto &t:report->transactions.block(id)){
            if(!opt.bounds.includes(t) || (opt.hideNak && t.reply==Nak))continue;
            if(opt.text.isEmpty() && (!out || count<skip)){++count;continue;}
            accept(t.row(report->hz));
            if(out && out->size()>=limit)break;
        }
    }else{
        const auto rows=id<0?report->endpoints:report->events.block(id);
        for(const auto &e:rows){
            if(matchesCategory(e,opt.category))accept(e);
            if(out && out->size()>=limit)break;
        }
    }
    return count;
}
QVector<Observation> ProtocolPages::page(u64 start,int limit)const{
    QVector<Observation> out;
    if(start>=count || limit<=0)return out;
    if(opt.filtered()){
        auto block=std::upper_bound(matches.cbegin(),matches.cend(),start,
            [](u64 n,const Block &b){return n<b.end;});
        while(block!=matches.cend() && out.size()<limit){
            const u64 begin=block==matches.cbegin()?0:(block-1)->end;
            read(block->id,int(start-begin),limit,&out);
            start=block->end;
            ++block;
        }
    }else{
        const u64 prefix=opt.transactions?0:report->endpoints.size();
        if(start<prefix){read(-1,int(start),limit,&out);start=prefix;}
        const int capacity=opt.transactions?report->transactions.capacity:report->events.capacity;
        while(start<count && out.size()<limit){
            read(int((start-prefix)/capacity),int((start-prefix)%capacity),limit,&out);
            start+=capacity-(start-prefix)%capacity;
        }
    }
    return out;
}
namespace {
template<class Index,class Visit>
void inWindow(const Index &index,u64 first,u64 last,const Cancel &cancelled,Visit visit){
    for(int b=0;b<index.blocks() && !cancelled();++b){
        if(!index.inTime(b,first,last))continue;
        for(const auto &e:index.block(b))
            if(e.tick!=UINT64_MAX && e.tick<=last && e.tick+e.span>=first)visit(e);
    }
}
}
TimeLanes timeWindow(const TrafficReport &r,const iso::Report *media,u64 left,u64 right,
                     int width,Cancel cancelled){
    require(right>left && width>0,"无效时间窗口");
    TimeLanes lanes;
    lanes[0].name="BUS";
    auto x=[&](u64 t){return int(double(qBound(left,t,right)-left)*width/(right-left));};
    auto add=[&](const Observation &e,int key,QString name,int rank){
        auto &lane=lanes[key];lane.name=std::move(name);
        auto &m=lane.marks[x(e.tick)];
        if(m.rank<rank || (m.rank==rank && e.span>m.row.span))m={e,rank};
    };
    auto laneName=[](int addr,int ep){
        return QString("D%1   EP%2 %3").arg(addr).arg(ep&15).arg(!ep?"":ep&128?"IN":"OUT");
    };
    inWindow(r.bus,left,right,cancelled,[&](const Observation &e){
        add(e,0,"BUS",e.kind==EventKind::Bus?4:5);
    });
    inWindow(r.events,left,right,cancelled,[&](const Observation &e){
        switch(e.kind){
        case EventKind::Poll:add(e,1000+e.address*256+e.endpoint,laneName(e.address,e.endpoint),1);break;
        case EventKind::Control:add(e,1,"Control",e.abnormal()?5:3);break;
        case EventKind::Scsi:case EventKind::Partial:add(e,2,"Transfer",e.abnormal()?5:2);break;
        case EventKind::ReceiveError:case EventKind::Stall:add(e,0,"BUS",5);break;
        case EventKind::Data:if(e.code!="ISO")add(e,3,"Data",2);break;
        default:break;
        }
    });
    const auto edges=busEdges(r,cancelled,left,right);
    NakRuns runs(edges,[&](const Observation &row){
        if(row.naks<2 || x(row.tick+row.span)-x(row.tick)>4.*row.naks)return;
        auto &lane=lanes[1000+row.address*256+row.endpoint];
        int first=x(row.tick),last=x(row.tick+row.span);
        // Never overwrite an error or a successful transfer in the same pixel.
        while(first<=last && lane.marks.value(first).rank>1)++first;
        if(first>last)return;
        auto it=lane.marks.lowerBound(first);
        while(it!=lane.marks.end() && it.key()<=last){
            if(it->rank==1)it=lane.marks.erase(it);else ++it;
        }
        auto label=row;
        label.summary=QString("NAK × %1 · %2").arg(row.naks).arg(durationText(row.span,r.hz));
        lane.marks[first]={label,1};
    });
    inWindow(r.transactions,left,right,cancelled,[&](const Transaction &t){
        if(t.reply==Nak)runs.push(t,r.hz);else runs.flush();
        int rank=t.reply==Stall || (t.flags&Transaction::Broken)?5:
                 t.reply==Nak?1:t.token==Setup?4:t.token==In?3:2;
        int key=1000+t.addr*256+t.endpoint;
        auto &lane=lanes[key];
        auto old=lane.marks.constFind(x(t.tick));
        if(old!=lane.marks.cend() && old->rank>=rank)return;
        add(t.row(r.hz),key,laneName(t.addr,t.endpoint),rank);
    });
    runs.flush();
    if(media)inWindow(media->periods,left,right,cancelled,[&](const iso::Period &p){
        auto e=periodRow(p);
        add(e,40000+e.address*256+e.endpoint,e.label()+" "+laneName(e.address,e.endpoint),
            e.code=="FRAME_ERROR" || e.code=="FRAME_PARTIAL"?5:4);
    });
    return lanes;
}
}
