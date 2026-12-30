#include "context.h"
#include <QtEndian>
#include <QSet>

namespace uba::control {
bool Config::parse(const QByteArray &b){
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
        }else if(d[1]==0x21 && fn.cls==3 && d[0]>=6){
            for(int j=6;j+2<d[0];j+=3)
                if(d[j]==0x22)functions[fn.iface*256+fn.alt].reportLength=qFromLittleEndian<quint16>(d+j+1);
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
namespace {
QString numbers(QList<int> ids){
    QStringList parts;
    for(int id:ids)parts<<QString::number(id);
    return parts.join("、");
}
}
const Config *Context::configuration()const{
    if(conflict)return nullptr;
    if(current<0 && count<=1 && configs.size()==1)return &configs.first();
    return declared(current);
}
const Config *Context::declared(int value)const{
    auto it=configs.constFind(value);
    return it==configs.cend()?nullptr:&it.value();
}
u64 Context::Report::source(int key)const{
    auto it=packets.upperBound(layout.reports.value(key).offset);
    return it==packets.cbegin()?0:(--it).value();
}
void Context::observe(const Request &q){
    if(!q.completed())return;
    const auto &b=q.body;
    if(q.type==0x80 && q.request==6 && !b.isEmpty()){
        if(q.value==0x100 && b.size()==18 && b[0]==18 && b[1]==1){
            if(count>=0 && count!=quint8(b[17]))conflict=true;
            count=quint8(b[17]);devicePacket=q.packets.value(0);
        }else if((q.value>>8)==2){
            Config c;
            if(!c.parse(b))return;
            const int value=quint8(b[5]),index=q.value&255;
            if((indices.contains(index) && indices[index]!=value) ||
               (indices.key(value,index)!=index) ||
               (configs.contains(value) && configs[value].bytes!=b))conflict=true;
            if(configs.size()>=8 && !configs.contains(value))return;
            c.bytes=b;
            for(auto seq:q.packets)c.sources.append(seq);
            indices[index]=value;
            configs[value]=std::move(c);
        }else if(q.value==0x3ee && b.size()==18 && b.startsWith(QByteArray::fromHex("12034d00530046005400310030003000"))){
            msVendor=quint8(b[16]);msPacket=q.packets.value(0);
        }
    }else if(q.type==0x81 && q.request==6 && q.value==0x2200 && q.index<256){
        auto &report=reports[q.index];
        if(report.bytes.startsWith(b))return;
        if(!b.startsWith(report.bytes)){report.conflict=true;return;}
        report.layout=HidLayout::parse(b);report.bytes=b;report.packets=q.packets;
    }else if(q.type==0 && q.request==9 && q.value<256 && !q.size && !q.index){
        current=q.value;alternates.clear();reports.clear();
    }else if(q.type==0x80 && q.request==8 && !q.value && !q.index && q.size==1 && b.size()==1){
        int value=quint8(b[0]);
        if(current>=0 && current!=value){alternates.clear();reports.clear();}
        current=value;
    }else if(q.index<256){
        if(q.type==1 && q.request==11 && !q.size && q.value<256){
            alternates[q.index]=q.value;reports.remove(q.index);
        }else if(q.type==0x81 && q.request==10 && !q.value && q.size==1 && b.size()==1){
            int alt=quint8(b[0]);
            if(alternates.value(q.index,alt)!=alt)reports.remove(q.index);
            alternates[q.index]=alt;
        }
    }
}

Diagnosis Context::explain(const Fields &q)const{
    Diagnosis d;
    const Config *cfg=configuration();
    const bool property=q.type==0xc1 && q.request==msVendor && q.index==5;
    const int id=property?q.value&255:q.index&255;
    const auto fn=cfg && (q.index<256 || property)?cfg->functions.value(id*256+alternates.value(id)):Function{};
    d.code=property?QString("MS_EXTENDED_PROPERTIES"):requestCode(q,fn);
    if(d.code=="SET_CONFIGURATION" && q.value==0){
        d.message="配置 0 · 取消配置";return d;
    }
    if(conflict){
        d.message="配置描述符冲突，无法判断";return d;
    }
    if(d.code=="SET_CONFIGURATION"){
        if(devicePacket)d.sources.append(devicePacket);
        for(const auto &c:configs)d.sources+=c.sources;
        bool complete=count>0 && count==indices.size() && indices.lastKey()==count-1;
        if(configs.contains(q.value))d.message=QString("配置 %1 已声明").arg(q.value);
        else if(complete){
            d.warning=true;
            d.message=QString("未声明配置 %1 · 有效配置 %2").arg(q.value).arg(numbers(configs.keys()));
        }else d.message=QString("请求配置 %1 · 缺少完整配置值列表，无法判断").arg(q.value);
        return d;
    }
    if(property)d.sources.append(msPacket);
    if(!property && ((q.type&31)!=1 || (q.type&0x60)>=0x40 || q.index>=256 ||
                     ((q.type&0x60)==0 && d.code.startsWith("REQUEST_")))){
        d.message=(q.type&0x60)==0x40?"厂商请求 · 缺少协议依据，保留原始字段":"未做接口或报告检查";
        return d;
    }
    QStringList notes;
    if(cfg){
        d.sources+=cfg->sources;
        QList<int> ids,alts;
        for(const auto &f:cfg->functions){
            if(ids.isEmpty() || ids.last()!=f.iface)ids<<f.iface;
            if(id==f.iface)alts<<f.alt;
        }
        if(current<0)notes<<"按已见配置（活动配置未确认）";
        if(alts.isEmpty()){
            notes<<QString("接口 %1 越界 · 有效接口 %2").arg(id).arg(numbers(ids));d.warning=true;
        }else if(d.code=="SET_INTERFACE"){
            d.warning=!alts.contains(q.value);
            notes<<QString("接口 %1 %2备用设置 %3 · 已声明 %4").arg(id).arg(d.warning?"不支持":"支持").arg(q.value).arg(numbers(alts));
        }else notes<<QString("接口 %1 已声明").arg(id);
    }else notes<<QString("接口 %1 · 缺少当前完整配置依据").arg(id);
    if(!d.warning && current!=0 && ((q.type==0x21 && q.request==9) || (q.type==0xa1 && q.request==1)) &&
       (fn.cls==3 || (fn.iface<0 && reports.contains(id)))){
        auto r=reports.constFind(id);
        if(r==reports.cend())notes<<"未见 HID 报告描述符";
        else{
            if(auto seq=r->source(q.value))d.sources.append(seq);
            if(fn.iface<0)d.candidate="HID_"+QString(q.request==9?"SET_REPORT":"GET_REPORT");
            if(r->conflict)notes<<"报告描述符冲突，无法判断";
            else if(fn.reportLength && r->bytes.size()!=fn.reportLength)notes<<"报告描述符与声明长度不符，无法判断";
            else if(!r->layout.error.isEmpty())notes<<r->layout.error;
            else if(!r->layout.reports.contains(q.value))notes<<"已见报告中未找到该类型和 ID";
            else{
                const int expected=r->layout.reports[q.value].bytes(q.value&255);
                notes<<QString("按已见 HID %1 · %2 B").arg(HidLayout::label(q.value)).arg(expected);
                if(q.request==9 && q.size!=expected){
                    notes<<QString(q.size>expected?"超出 %1 B":"少 %1 B").arg(qAbs(q.size-expected));d.warning=true;
                }else notes<<QString("请求 %1 B").arg(q.size);
            }
        }
    }else if(!d.warning && (q.type&0x60)==0x20 && fn.iface<0)notes<<"接口类未确认";
    d.message=notes.join(" · ");
    return d;
}
}
