#include "charts.h"
#include "results.h"
#include "workspaceformat.h"
#include <QRegularExpression>
#include <cmath>

namespace uba::engine::charts {
namespace {
using namespace channel;
using workspace::readCharts;
Json find(Json b,QString id){
    auto chart=b["charts"].toObject().value(id).toObject();
    require(!chart.isEmpty(),"当前会话没有图表 "+id);
    return chart;
}
void checkFiles(Json chart,Json archives){
    for(auto key:chart["archive_ids"].toArray()){
        auto id=key.toString();
        require(archives.contains(id),"未知归档 "+id);
        verifyArchive(archives.value(id).toObject());
    }
}
double scalar(QJsonValue v,QString name){
    require(v.isDouble() && std::isfinite(v.toDouble()) && std::abs(v.toDouble())<=1e18,
            "字段不存在或不是有效数值 "+name);
    return v.toDouble();
}
void validateSpec(Json spec){
    required(spec,"title");
    const QString type=required(spec,"type");
    require(QStringList{"line","bar","scatter","histogram"}.contains(type),"无效图型");
    auto x=spec["x_axis"].toObject();
    required(x,"label");required(spec["y_axis"].toObject(),"label");
    require(x["kind"]=="time" || x["kind"]=="number" || x["kind"]=="category","横轴类型无效");
    if(x["kind"]=="category")require(!x["labels"].toArray().isEmpty() && type!="histogram","分类轴需要标签，不能用于直方图");
    if(type=="histogram")require(scalar(spec["bin_width"],"bin_width")>=1e-12,"直方图需要正的 bin_width");
    for(auto v:spec["annotations"].toArray()){
        auto a=v.toObject();
        required(a,"label");
        if(a["type"]=="region")require(scalar(a["x"],"x")<scalar(a["x2"],"x2"),"标注区间需要 x < x2");
        else{
            require(a["type"]=="threshold" || a["type"]=="point","无效标注");
            scalar(a["y"],"y");
            if(a["type"]=="point")scalar(a["x"],"x");
        }
    }
    require(!spec["series"].toArray().isEmpty() && spec["series"].toArray().size()<=8,"需要 1–8 个系列");
}
class Resolver {
    Inputs input;
    Progress &progress;
    const Json spec;
    QMap<QString,PacketLookup> lookups;
    QStringList warnings,ids,interrupted;
    int samples=0,links=0;
    const bool histogram;
    void warn(QString text){if(!warnings.contains(text))warnings.append(text);}
    void include(QString id){
        if(ids.contains(id))return;
        require(input.archives.contains(id),"未知归档 "+id);
        auto info=input.archives.value(id).toObject();
        verifyArchive(info);
        for(auto w:info["warnings"].toArray())warn(w.toString());
        if(results::interrupted(info))interrupted.append(id);
        ids.append(id);
    }
    Json reference(Json item){
        require(++links<=16384,"图表证据过多，请缩小范围");
        if(item.contains("evidence_id")){
            require(!item.contains("archive_id") && !item.contains("seq") && !item.contains("last"),
                    "evidence_id 与手工包范围不能混用");
            Json found;
            for(auto e:input.session.value("evidence").toArray())
                if(e.toObject()["evidence_id"]==item["evidence_id"]){found=e.toObject();break;}
            require(!found.isEmpty(),"当前会话找不到该证据");
            item=found;
        }
        auto id=required(item,"archive_id");
        include(id);
        auto first=number(item,"seq"),last=number(item,"last",first);
        require(first && last>=first,"需要有效的 seq 和 last");
        auto &h=input.cache[id];
        if(!h)h=restore(input.archives.value(id).toObject(),progress);
        auto &lookup=lookups[id];
        lookup.get(*h->session,first);
        if(first!=last)lookup.get(*h->session,last);
        return {{"archive_id",id},{"seq",double(first)},{"last",double(last)}};
    }
    Array submitted(Json s){
        required(s,"method");
        for(auto key:{"task_id","result","x_field","y_field","input_index","first","last","start_tick","end_tick"})
            require(!s.contains(key),"AI 计算系列不能使用引擎结果字段 "+QString(key));
        Array result;
        bool uncertain=false;
        for(auto v:s["points"].toArray()){
            auto p=v.toObject();
            bool single=p.contains("archive_id") || p.contains("seq") || p.contains("last") || p.contains("evidence_id");
            require(!single || !p.contains("refs"),"不能同时使用单条证据与 refs");
            Array refs;
            if(single)refs.append(reference(p));
            for(auto r:p["refs"].toArray())refs.append(reference(r.toObject()));
            Json out{{"x",p.value("x")},{"y",p.value("y")},{"refs",refs},{"label",p.value("label")}};
            for(auto ref:refs)if(interrupted.contains(ref.toObject()["archive_id"].toString()))uncertain=true;
            if(!histogram)require(p.contains("y"),"AI 数据点缺少 y，缺数请显式填 null");
            else require(!p.contains("y"),"直方图按 x 原样本计数，请省略 y");
            result.append(out);
        }
        if(uncertain && spec["type"]=="line"){
            warn("AI 引用的归档不连续，仅绘制独立样本");
            for(int i=0;i<result.size();++i){
                auto p=result.at(i).toObject();p["break_before"]=true;result[i]=p;
            }
        }
        return result;
    }
    Array measured(Json s){
        require(!s.contains("method") && !s.contains("points"),"引擎系列只接受任务结果");
        auto task=required(s,"task_id");
        auto job=input.jobs.value(task).toObject();
        auto xf=required(s,"x_field"),yf=histogram?QString():required(s,"y_field");
        require(!histogram || !s.contains("y_field"),"直方图按 x_field 原样本计数，请省略 y_field");
        const auto data=results::select(job,s.value("result").toString("series"),
                                        s.value("input_index").toInt(-1),s,input.archives);
        for(auto w:data.warnings)warn(w);
        auto align=spec["x_axis"].toObject()["alignment"].toString();
        if(align=="first_success" || align=="first_transaction")
            require(xf=="elapsed_ms" && align==data.alignment,"横轴基准与任务 align 不符");
        Array result;
        for(const auto &sample:data.samples){
            include(sample.archive);
            const auto &origin=sample.origin;
            Array refs;
            if(origin.first)refs.append(Json{{"archive_id",sample.archive},{"seq",double(origin.first)},{"last",double(origin.last)}});
            Json p{{"x",sample.field(xf)},{"refs",refs}};
            if(!histogram)p["y"]=sample.field(yf);
            if(origin.breakBefore)p["break_before"]=true;
            if(origin.partial)warn(yf=="mib_s"?"尾桶速率按整周期折算":"尾桶不足一个周期");
            if(!origin.valid){
                if(histogram)continue;
                p["y"]=QJsonValue::Null;
            }
            result.append(p);
        }
        return result;
    }
    Array resolve(Json s){
        auto points=s["source"]=="ai"?submitted(s):measured(s);
        samples+=points.size();
        require(samples<=8192 && !points.isEmpty(),"系列无可绘制数据或每图超过 8192 个样本");
        const auto axis=spec["x_axis"].toObject();
        const double width=spec["bin_width"].toDouble(),origin=spec["bin_origin"].toDouble();
        struct Bin {int count=0;Array refs;};
        QMap<qint64,Bin> bins;
        for(auto v:points){
            const auto p=v.toObject();
            auto x=scalar(p["x"],"x");
            if(axis["kind"]=="category")require(x>=0 && x<axis["labels"].toArray().size() && x==std::floor(x),"分类索引越界");
            if(histogram){
                double index=std::floor((x-origin)/width);
                require(std::abs(index)<1e14,"分桶范围过大");
                auto &bin=bins[qint64(index)];
                ++bin.count;
                for(auto r:p["refs"].toArray())bin.refs.append(r);
            }else if(p["y"].isNull())warn("存在缺失值，已断线");
            else scalar(p["y"],"y");
        }
        if(!histogram)return points;
        Array out;
        for(auto i=bins.cbegin();i!=bins.cend();++i){
            double x=origin+i.key()*width;
            require(std::isfinite(x) && std::abs(x)<=1e18 && x+width>x && x+width<=1e18,"直方图区间无效");
            out.append(Json{{"x",x},{"x2",x+width},{"y",i->count},{"refs",i->refs}});
        }
        return out;
    }
public:
    Resolver(Inputs in,Progress &p,Json config):input(std::move(in)),progress(p),spec(config),histogram(spec["type"]=="histogram"){}
    Json build(){
        validateSpec(spec);
        static const char *colors[]={"#007e76","#c35619","#5465c2","#a93871","#197db5","#886022","#558139","#7246a2"};
        static const QRegularExpression valid("^#[0-9a-fA-F]{6}$");
        Array series;
        for(auto v:spec["series"].toArray()){
            auto s=v.toObject();
            auto name=required(s,"name");
            require(s["source"]=="ai" || s["source"]=="engine","系列来源无效");
            auto color=s.value("color").toString(colors[series.size()]);
            require(valid.match(color).hasMatch(),"颜色需要 #RRGGBB");
            series.append(Json{{"name",name},{"color",color},{"source",s["source"]},{"task_id",s.value("task_id")},
                {"method",s.value("method")},{"points",resolve(s)}});
        }
        auto axis=spec["x_axis"].toObject();
        if(ids.size()>1 && axis["kind"]=="time")required(axis,"alignment");
        return {{"spec",spec},{"series",series},{"archive_ids",Array::fromStringList(ids)},
                {"warnings",Array::fromStringList(warnings)}};
    }
};
}
Json prepare(Json args,Inputs input,Progress &p){
    auto sid=required(input.session,"session_id");
    auto id=args.take("chart_id").toString();
    auto version=number(args,"version");
    args.remove("version");args.remove("session_id");
    auto spec=args;
    if(!id.isEmpty()){
        auto old=find(readCharts(sid),id);
        require(version==number(old,"version"),"版本冲突，请重新 chart_get");
        spec=old.value("spec").toObject();
        for(auto i=args.begin();i!=args.end();++i)spec[i.key()]=i.value();
    }else id=sid+"."+uuid();
    auto chart=Resolver(std::move(input),p,spec).build();
    chart["chart_id"]=id;chart["session_id"]=sid;chart["version"]=double(version+1);
    return chart;
}
Json commit(Json candidate,Json archives){
    auto sid=required(candidate,"session_id"),id=required(candidate,"chart_id");
    auto b=readCharts(sid),charts=b.value("charts").toObject();
    auto order=b["order"].toArray();
    // Another worker may have won while this one validated packet ranges.
    require(number(charts.value(id).toObject(),"version")+1==number(candidate,"version"),"版本冲突，请重新 chart_get");
    checkFiles(candidate,archives);
    if(!charts.contains(id))order.append(id);
    charts[id]=candidate;
    require(charts.size()<=24,"每会话最多保存 24 张图表");
    b["charts"]=charts;b["order"]=order;
    require(QJsonDocument(b).toJson(QJsonDocument::Compact).size()<=16*1024*1024,"图表超过会话 16 MiB 上限");
    write(workspace::chartPath(sid),workspace::document(b));
    return candidate;
}
Json get(QString id,Json archives){
    auto j=find(readCharts(id.section('.',0,0)),id);
    try{checkFiles(j,archives);}
    catch(const Failure &e){
        auto warnings=j["warnings"].toArray();warnings.append(e.text);j["warnings"]=warnings;
    }
    return j;
}
Json list(QString sid){
    auto b=readCharts(sid);
    Array rows;
    for(auto v:b["order"].toArray()){
        auto j=find(b,v.toString()),spec=j["spec"].toObject();
        rows.append(Json{{"chart_id",v},{"title",spec["title"]},{"type",spec["type"]},{"version",j["version"]},
                         {"warnings",j["warnings"]}});
    }
    b.remove("charts");b["rows"]=rows;
    return b;
}
Json present(QString sid,Json args,Json archives){
    auto b=readCharts(sid);
    auto order=args.contains("chart_ids")?args["chart_ids"].toArray():b["order"].toArray();
    require(!order.isEmpty(),"会话中没有图表");
    Array selected;
    for(auto v:order){
        require(!selected.contains(v),"图表 ID 重复");
        checkFiles(find(b,v.toString()),archives);
        selected.append(v);
    }
    auto layout=args["layout"].toString(b["layout"].toString());
    require(layout=="columns" || layout=="stack","未知图表布局");
    b["visible"]=selected;b["layout"]=layout;
    write(workspace::chartPath(sid),workspace::document(b));
    return {{"session_id",sid},{"chart_ids",selected},{"layout",layout},{"op","view_show_charts"}};
}
}
