#include "draft.h"
#include <QJsonDocument>
#include <QStringList>

namespace uba::policy {
QString compact(const QJsonObject &o){
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
CapturePolicy compile(const QString &text,bool fs){
    require(text.toUtf8().size()<=65536,"策略超过 64 KiB");
    auto result=CapturePolicy::fromJson(text);
    result.setFullSpeed(fs);
    return result;
}
Draft Draft::parse(const QString &text){
    compile(text,false);
    Draft d;
    auto &obj=d.options;
    obj=QJsonDocument::fromJson(text.toUtf8()).object();
    d.pre=obj.take("pre_ms").toInt(-1);d.post=obj.take("post_ms").toInt(-1);
    const auto rules=obj.take("rules").toArray();
    for(int i=0;i<rules.size();++i){
        auto rule=rules.at(i).toObject();
        if(rule["action"]=="trigger"){d.triggers[i]=rule;d.source=Source::Data;}
        else d.filters[i]=rule;
    }
    d.steps=obj.take("steps").toArray();
    if(d.source==Source::Data || d.steps.isEmpty())return d;
    d.source=Source::Advanced;
    if(d.steps.size()!=1)return d;
    auto s=d.steps.first().toObject();
    if(s["event"]=="setup"){
        try{
            d.pattern=control::Pattern::fromStep(s);
            d.source=Source::Setup;
        }catch(const Failure &){return d;} // retain advanced masks and actions verbatim
    }else{
        const auto event=s.take("event").toString();
        if(!QStringList{"reset","resume","suspend"}.contains(event))return d;
        if(s.contains("actions") && s.take("actions").toArray()!=QJsonArray{"trigger"})return d;
        if(!s.isEmpty())return d;
        d.source=Source::Bus;d.bus=event;
    }
    d.steps={};
    return d;
}
void Draft::setSetup(const control::Pattern &p){
    require(source==Source::Setup || source==Source::None,"已有其他触发源，请在采集策略中切换或移除");
    if(source==Source::None){pre=options.value("stats_ms").toInt()?-1:SetupPreMs;post=SetupPostMs;}
    source=Source::Setup;pattern=p;
}
void Draft::addData(const Packet &p){
    require(p.data() && !p.bad() && !p.inferred && p.addr>=0 && p.ep>=0 &&
            (p.token==In || p.token==Out),"请选择已关联到 IN 或 OUT 的有效 DATA 包");
    require(source==Source::Data || source==Source::None,"已有事件触发源，请先在采集策略中切换");
    int i=0;
    while(i<4 && (!filters[i].isEmpty() || !triggers[i].isEmpty()))++i;
    require(i<4,"已有四条规则，请先停用其中一条");
    QJsonObject rule{{"action","trigger"},{"direction",p.token==In?"in":"out"},
                     {"endpoints",QJsonArray{p.ep}},{"address",p.addr}};
    u32 mask=0,value=0;
    for(int j=0;j<qMin(4,p.prefixSize());++j){
        mask|=255u<<(8*j);value|=u32(quint8(p.raw[j+1]))<<(8*j);
    }
    if(mask){rule["mask"]=double(mask);rule["value"]=double(value);}
    else rule["max_payload"]=0;
    triggers[i]=rule;source=Source::Data;
}
QString Draft::json(bool fs)const{
    auto o=options;
    QJsonArray rules;
    bool data=false;
    for(int i=0;i<4;++i){
        if(source==Source::Data && !triggers[i].isEmpty()){
            require(filters[i].isEmpty(),QString("规则 %1 同时用于过滤与触发，请释放一个位置").arg(i+1));
            rules.append(triggers[i]);data=true;
        }else if(!filters[i].isEmpty())rules.append(filters[i]);
    }
    if(!rules.isEmpty())o["rules"]=rules;
    switch(source){
    case Source::None:break;
    case Source::Setup:o["steps"]=QJsonArray{pattern.step()};break;
    case Source::Bus:o["steps"]=QJsonArray{QJsonObject{{"event",bus},{"actions",QJsonArray{"trigger"}}}};break;
    case Source::Data:
        require(data,"请在触发条件中启用至少一条 DATA 触发规则");
        if(!steps.isEmpty())o["steps"]=steps;
        break;
    case Source::Advanced:
        require(!steps.isEmpty(),"请添加事件步骤，或选择不触发");
        o["steps"]=steps;break;
    }
    if(source!=Source::None){
        if(pre>=0)o["pre_ms"]=pre;
        if(post>=0)o["post_ms"]=post;
    }
    const auto text=compact(o);
    compile(text,fs);
    return text;
}
QString Draft::summary()const{
    QStringList parts;
    switch(source){
    case Source::None:parts<<"不触发";break;
    case Source::Setup:
        parts<<QString("SETUP  EP0 · 地址 %1   %2").arg(pattern.address<0?"任意":QString::number(pattern.address),pattern.text());
        break;
    case Source::Bus:parts<<"总线 · "+bus.toUpper();break;
    case Source::Data:parts<<"DATA 触发";break;
    case Source::Advanced:parts<<QString("事件序列 %1 步").arg(steps.size());break;
    }
    if(source!=Source::None){
        if(pre>=0)parts<<QString("触发前 %1 ms").arg(pre);
        if(post>=0)parts<<QString("触发后 %1 ms").arg(post);
    }
    int keep=0,slice=0;
    for(auto &rule:filters){
        keep+=rule["action"]=="keep";slice+=rule["action"]=="slice";
    }
    if(keep)parts<<QString("保留 %1 条").arg(keep);
    if(slice)parts<<QString("截短 %1 条").arg(slice);
    if(options["sof"].toBool())parts<<"SOF";
    if(options["lpm"].toBool())parts<<"LPM";
    if(options["in_nak"].toBool() || options["ping_nak"].toBool())
        parts<<(options["nak_summary_ms"].toInt()?QString("NAK 汇总 %1 ms").arg(options["nak_summary_ms"].toInt()):"NAK 无损");
    if(options["stats_ms"].toInt())parts<<QString(options["stats_only"].toBool()?"仅统计 %1 ms":"统计 %1 ms").arg(options["stats_ms"].toInt());
    return parts.join("   ·   ");
}
}
