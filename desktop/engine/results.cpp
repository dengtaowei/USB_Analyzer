#include "results.h"
#include "channel.h"

namespace uba::engine {
Page::Page(Json a):skip(a.value("offset").toInt()),limit(a.value("limit").toInt(32)){
    require(skip>=0 && limit>=1 && limit<=256,"分页需要非负 offset 和 1–256 条 limit");
}
void Page::add(Json values,SampleOrigin origin){
    rows.append(results::measured(values,origin));
}
Json Page::json()const{
    return {{"offset",skip},{"limit",limit},{"total",double(count)},{"rows",rows},
            {"more",u64(skip)+rows.size()<count}};
}
namespace results {
namespace {
constexpr int schema=1;
QString path(QString id){return "results/"+id+".json";}
Json load(const Json &job){
    auto data=channel::read(path(required(job,"task_id")));
    require(!data.contains("_schema") || data.value("_schema")==schema,"分析结果版本不支持，请重新分析");
    return data;
}
SampleOrigin decode(const Json &metadata){
    require(metadata.value("valid").isBool() && metadata.value("break_before").isBool() &&
            metadata.value("partial").isBool() && metadata.value("segment").isDouble(),"分析结果缺少样本元数据");
    auto first=number(metadata,"first"),last=number(metadata,"last");
    require(last>=first && (first || !last),"分析结果的原包范围无效");
    return {first,last,number(metadata,"tick",UINT64_MAX),metadata.value("segment").toInt(),
            metadata.value("valid").toBool(),metadata.value("break_before").toBool(),metadata.value("partial").toBool()};
}
Json projectPage(Json page,const Array &fields){
    if(!page.value("rows").isArray())return page;
    Array rows;
    for(auto v:page.value("rows").toArray()){
        auto row=v.toObject();
        row.remove("_sample");
        if(fields.isEmpty())rows.append(row);
        else{
            Json visible;
            for(auto k:fields)visible[k.toString()]=row.value(k.toString());
            rows.append(visible);
        }
    }
    page["rows"]=rows;
    return page;
}
}
Json measured(Json values,SampleOrigin origin){
    Json meta{{"valid",origin.valid},{"break_before",origin.breakBefore},{"partial",origin.partial},
              {"segment",origin.segment}};
    if(origin.first){
        meta["first"]=double(origin.first);
        meta["last"]=double(origin.last?origin.last:origin.first);
    }
    if(origin.tick!=UINT64_MAX)meta["tick"]=double(origin.tick);
    values["_sample"]=meta;
    return values;
}
void save(QString id,Json full){
    full["_schema"]=schema;
    channel::write(path(id),full);
}
Json forClient(Json full,Json params){
    full.remove("_schema");full.remove("_sample");
    const auto fields=params.value("fields").toArray();
    if(full.value("comparisons").isArray()){
        const auto inputs=params.value("inputs").toArray();
        const auto comparisons=full.value("comparisons").toArray();
        require(inputs.size()==comparisons.size(),"对比结果与输入数量不符");
        Array rows;
        for(int i=0;i<inputs.size();++i)
            rows.append(forClient(comparisons.at(i).toObject(),inputs.at(i).toObject()));
        full["comparisons"]=rows;
    }
    if(full.value("series").isObject())full["series"]=projectPage(full.value("series").toObject(),fields);
    return projectPage(full,fields);
}
Json forClient(Json job){return forClient(load(job),job.value("parameters").toObject());}
Json summary(Json full){
    if(full.value("comparisons").isArray()){
        Array rows;
        for(auto item:full.value("comparisons").toArray())rows.append(summary(item.toObject()));
        return {{"comparisons",rows}};
    }
    for(QString key:{"_sample","_schema","series","rows","events","streams"})full.remove(key);
    for(QString key:{"interval","retry_wait","success_interval","report_interval","poll_interval","request_wait"}){
        if(full.value(key).isObject()){
            auto v=full[key].toObject();v.remove("histogram_upper_us");full[key]=v;
        }
    }
    return full;
}
bool interrupted(const Json &info){
    for(auto k:{"gaps","lost","filtered","skipped","clipped","summarizedNak","statsPackets","foldedSof","lpmGroups"})
        if(info.value(k).toDouble()>0)return true;
    return false;
}
QJsonValue Sample::field(QString name)const{
    require(values.contains(name),"结果字段不存在 "+name);
    auto value=values.value(name);
    // The protocol API exposes some 64-bit identifiers as decimal strings.
    if(value.isString() && (name=="first" || name=="seq" || name=="last" || name=="tick" ||
                            name=="start_tick" || name=="end_tick")){
        bool ok=false;
        auto n=value.toString().toULongLong(&ok);
        require(ok && n<=9007199254740991ULL,"无效包号或时间字段 "+name);
        return double(n);
    }
    return value;
}
Series select(const Json &job,QString source,int inputIndex,Json bounds,const Json &archives){
    require(job["status"]=="done","分析任务不存在或尚未成功完成");
    auto full=load(job);
    require(full.take("_schema")==schema,"旧任务未保存完整样本契约，请重新分析后绘图");
    if(inputIndex>=0){
        auto comparisons=full.value("comparisons").toArray();
        require(inputIndex<comparisons.size(),"比较任务 input_index 越界");
        full=comparisons.at(inputIndex).toObject();
    }
    Series result;
    auto page=source=="series"?full.value("series").toObject():full;
    Array rows;
    if(source=="summary")rows.append(full);
    else if(source=="comparisons")rows=full.value("comparisons").toArray();
    else if(source=="series" || source=="rows")rows=page.value("rows").toArray();
    else throw Failure{"无效结果序列"};
    require(!rows.isEmpty(),"结果序列为空或不存在 "+source);
    auto params=full.value("parameters").toObject();
    if(source=="series" && params["series"]=="periods")
        result.alignment=params.value("align").toString("first_transaction");
    if(page.value("more").toBool() || page.value("offset").toInt())result.warnings<<"仅显示任务已返回的分页数据";
    for(auto w:full.value("warnings").toArray())result.warnings<<w.toString();
    const auto base=full.value("archive_id").toString(job.value("archive_id").toString());
    const bool bySeq=bounds.contains("first") || bounds.contains("last");
    const bool byTick=bounds.contains("start_tick") || bounds.contains("end_tick");
    Range range(bounds);
    int previous=-1;
    bool split=false;
    for(auto v:rows){
        auto values=v.toObject();
        auto archive=source=="comparisons"?required(values,"archive_id"):base;
        require(archives.contains(archive),"未知归档 "+archive);
        if(source=="comparisons")for(auto w:values.value("warnings").toArray())result.warnings<<w.toString();
        SampleOrigin origin;
        if(source!="summary" || values.contains("_sample"))origin=decode(values.take("_sample").toObject());
        if(bySeq)require(origin.first,"结果缺少包号，无法按包过滤");
        if(byTick)require(origin.tick!=UINT64_MAX,"结果缺少 tick，无法按时间过滤");
        if(!range.contains(origin.first,origin.tick)){split=!result.samples.isEmpty();continue;}
        if(origin.segment<0 && interrupted(archives.value(archive).toObject())){
            origin.breakBefore=true;
            result.warnings<<"无法确认缺口位置，仅绘制独立样本";
        }
        origin.breakBefore|=split || (previous>=0 && previous!=origin.segment);
        split=false;
        previous=origin.segment;
        if(origin.breakBefore)result.warnings<<"记录不连续，已断线";
        if(!origin.valid)result.warnings<<"无效或跨缺口的样本已排除";
        result.samples.append({archive,origin,values});
    }
    result.warnings.removeDuplicates();
    return result;
}
}
}
