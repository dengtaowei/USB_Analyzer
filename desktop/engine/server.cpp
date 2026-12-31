#include "server.h"
#include "results.h"
#include "channel.h"
#include "charts.h"
#include "../instrumentlock.h"
#include <QtConcurrentRun>
#include <QRegularExpression>
#include <QCoreApplication>
#include <cstdio>

namespace uba::engine {
using namespace channel;
namespace {
Json get(Json records,QString id){
    require(records.contains(id),"记录不存在 "+id);
    return records.value(id).toObject();
}
Json merge(Json target,Json patch){
    for(auto i=patch.begin();i!=patch.end();++i)target[i.key()]=i.value();
    return target;
}
Json list(Json records,Json args,QString op){
    Page page(args);
    QVector<Json> rows;
    for(auto v:records){
        auto j=v.toObject();
        if(args.contains("session_id") && args["session_id"]!=j["session_id"])continue;
        if(op=="capture_list" && j["op"]!="capture_start")continue;
        rows.append(j);
    }
    std::sort(rows.begin(),rows.end(),[](Json x,Json y){return x["created"].toDouble()>y["created"].toDouble();});
    for(auto j:rows)if(page.wanted())page.add(j);
    return results::forClient(page.json(),args);
}
QVector<DeviceInfo> devices(){
    auto backend=desktopServices().backend;
    return backend.discover?backend.discover():QVector<DeviceInfo>();
}
DeviceInfo findDevice(QString id){
    auto d=devices();
    if(d.size()==1 && id.isEmpty())return d.first();
    for(auto &v:d)if(v.id==id)return v;
    throw Failure{"请选择一台已连接的分析仪"};
}
}
Server::Server(){
    workers.setMaxThreadCount(4);
    acquisition.setMaxThreadCount(1);
    clock.start();
}
Json Server::status(QString id)const{
    Json j=get(state.jobs(),id);
    if(pending.contains(id)){
        auto p=pending.value(id).progress;
        j["progress"]=p->percent.load();
        j["live"]=p->snapshot();
        j["stopping"]=bool(p->cancel);
    }
    return j;
}
void Server::publish(){
    Json progress;
    for(auto i=pending.cbegin();i!=pending.cend();++i){
        if(!i->reply.isEmpty())continue;
        const auto p=i->progress;
        progress[i.key()]=Json{{"progress",p->percent.load()},{"live",p->snapshot()},{"stopping",bool(p->cancel)}};
    }
    state.publish(progress);
}
Json Server::start(QString op,Json a,QString client,QString reply){
    const bool live=op=="capture_start",opening=op=="archive_open",compare=op=="capture_compare";
    const bool measure=op.endsWith("_analyze") && op!="iso_analyze" && op!="audio_analyze";
    const bool async=live || opening || compare || measure || op=="policy_preview" || op=="archive_export" || a.take("async").toBool();
    require(pending.size()<32,"等待队列已满");
    auto session=a.value("session_id").toString();
    if(!session.isEmpty())get(state.sessions(),session);
    const auto id=async?uuid():QFileInfo(reply).baseName();
    auto aid=live || opening?uuid():a.value("archive_id").toString();
    Job job;
    StreamFactory open;
    if(live){
        require(!state.isManual(),"已人工接管，需在工作台释放");
        require(state.active().isEmpty(),"采集器忙，当前任务 "+state.active());
        auto device=state.device(client);
        require(!device.isEmpty(),"请先使用 device_connect 选择分析仪");
        require(!InstrumentLock::busy(),"采集器正由其他任务使用");
        auto cfg=state.configuration(client);
        require(!cfg.isEmpty(),"请先执行 capture_configure");
        a=merge(a,cfg);a["device_id"]=device;
        job.policy=policy(a);
        job.ms=int(number(a,"duration_ms",1000));
        job.path=a.value("path").toString(file("captures/"+aid+".uba"));
        require(job.path.endsWith(".uba",Qt::CaseInsensitive) && QDir::isAbsolutePath(job.path),"需要 .uba 绝对路径");
        a["path"]=job.path;
        open=[device]{return findDevice(device).open();};
    }else if(opening){
        auto src=required(a,"path");
        require(QFileInfo(src).isFile() && QDir::isAbsolutePath(src),"请选择存在的归档绝对路径");
        job.path=src.endsWith(".zst",Qt::CaseInsensitive)?file("cache/"+aid+".uba"):src;
    }else if(op=="policy_preview"){
        a["mode"]="FILTER";
        policy(a);
    }
    Array inputs=compare?a["inputs"].toArray():Array{a};
    if(compare)require(inputs.size()>=2 && inputs.size()<=12,"对比需 2–12 组归档参数");
    QVector<Handle> handles;
    QVector<Json> sources;
    if(!live && !opening)for(auto v:inputs){
        auto key=required(v.toObject(),"archive_id");
        sources.append(get(state.archives(),key));
        handles.append(cache.value(key));
    }
    Json row{{"task_id",id},{"archive_id",aid},{"op",op},{"created",now()},{"client",client},
        {"analysis_version",analysisVersion()},
        {"session_id",session},{"parameters",a},{"status","running"},{"progress",0}};
    // No worker can issue START before the intent is durable.
    if(async)state.beginTask(row,live);
    auto p=std::make_shared<Progress>();
    auto future=QtConcurrent::run(live?&acquisition:&workers,[=]() -> Result {
        Result r;
        try{
            p->check();
            if(live || opening){
                r.handle=load(aid,job,a,open,*p);
                r.data=r.handle->info;
            }else{
                Array results;
                for(int i=0;i<inputs.size();++i){
                    p->check();
                    auto item=inputs.at(i).toObject();
                    Handle h=handles.at(i);
                    if(!h)h=restore(sources.at(i),*p);
                    if(!compare)r.handle=h;
                    if(compare || measure)r.data=analyze(*h,item,*p);
                    else{
                        r.data=h->query(op,item,*p);
                        r.data["archive_id"]=h->id;
                        r.data["warnings"]=h->info["warnings"];
                        r.data["tick_hz"]=double(h->stats.hz);
                    }
                    if(compare)results.append(r.data);
                }
                if(compare)r.data={{"comparisons",results}};
            }
            if(op!="archive_export" && !live)p->check();
            if(async)results::save(id,r.data);
            else r.data=results::forClient(r.data,a);
        }catch(const Failure &e){r.error=e.text;}
        catch(const std::exception &e){r.error=QString::fromLocal8Bit(e.what());}
        catch(...){r.error="执行任务时发生未知错误";}
        return r;
    });
    pending.insert(id,{p,future,async?QString():reply,live,op=="session_add_evidence"});
    return async?row:Json{};
}
void Server::finish(QString id,Task &task){
    auto r=task.future.result();
    bool cancelled=task.progress->cancel && !task.capture && !r.error.isEmpty();
    if(r.handle && !cancelled && r.error.isEmpty()){
        auto key=r.handle->id;
        recent.removeAll(key);recent.append(key);cache.insert(key,r.handle);
        while(recent.size()>6)cache.remove(recent.takeFirst());
    }
    if(!task.reply.isEmpty()){
        if(task.chart && r.error.isEmpty())r.data=charts::commit(r.data,state.archives());
        if(task.evidence && r.error.isEmpty())r.data=state.appendEvidence(id,r.data);
        receipts.send(task.reply,r.error.isEmpty()?r.data:Json{{"error",r.error}});
        return;
    }
    Json j=get(state.jobs(),id);
    Json info,focus;
    if(task.capture && (r.data["stopped"].toBool() || r.error=="任务已取消"))
        cancelled=j["cancel_requested"].toBool();
    j["finished"]=now();
    j["status"]=cancelled?"cancelled":!r.error.isEmpty()?"failed":"done";
    j["progress"]=cancelled || !r.error.isEmpty()?task.progress->percent.load():100;
    if(!r.error.isEmpty() && !cancelled)j["error"]=r.error;
    if(r.error.isEmpty() && (!cancelled || task.capture)){
        if((task.capture || j["op"]=="archive_open") && r.handle){
            info=r.handle->info;
            info["created"]=j["created"];info["session_id"]=j["session_id"];info["task_id"]=id;
        }
        j["summary"]=results::summary(r.data);
        focus={{"task_id",id},{"archive_id",j["archive_id"]},{"seq",r.data["first"]}};
    }else if(j["op"]=="archive_open")QFile::remove(file("cache/"+j["archive_id"].toString()+".uba"));
    state.completeTask(j,info,focus);
}
Json Server::control(QString op,QString id,QString client){
    const auto &active=state.active();
    if(op.startsWith("manual_")){
        require(client=="@workspace","仅限本机工作台操作");
        if(op=="manual_release"){state.setManual(false);return {{"manual",false}};}
        require(active.isEmpty() || id==active,"采集任务已变化，请刷新后操作");
        if(op=="manual_takeover"){state.setManual(true);}
        if(active.isEmpty())return {{"manual",state.isManual()}};
    }
    auto job=get(state.jobs(),id);
    require(pending.contains(id) && (op=="task_cancel" || id==active),"任务已结束或不是采集");
    require(client=="@workspace" || job["client"]==client,"仅任务所属客户端或工作台可停止");
    pending[id].progress->cancel=true;
    if(op=="task_cancel")state.markCancelled(id);
    return status(id);
}
Json Server::dispatch(QString op,Json a,QString client,QString reply){
    auto id=a.value("task_id").toString(),sid=a.value("session_id").toString();
    if(op=="task_cancel" || op=="capture_stop" || op=="manual_stop" || op=="manual_takeover" || op=="manual_release")
        return control(op,id,client);
    const auto &active=state.active();
    const auto &jobs=state.jobs(),&sessions=state.sessions(),&archives=state.archives();
    if(op=="engine_status")return merge(state.metrics(),{{"pid",double(QCoreApplication::applicationPid())},{"active",active},
        {"manual",state.isManual()},{"receipts",receipts.status()},{"poll_ms",double(lastPollMs)}});
    if(op=="device_list" || op=="device_status" || op=="device_connect" || op=="device_disconnect"){
        if(op=="device_connect"){
            require(!state.isManual() && active.isEmpty(),"采集器已占用或被人工接管");
            auto device=findDevice(a.value("device_id").toString());
            InstrumentLock lock;lock.acquire();
            auto probe=device.open();
            state.selectDevice(client,device.id);
        }
        if(op=="device_disconnect")state.selectDevice(client,{});
        Array ids;
        for(auto d:devices())ids.append(d.id);
        QString target=state.device(client);
        Json j{{"devices",ids},{"device_id",target},{"connected",ids.contains(target)},
               {"active",active},{"manual",state.isManual()},{"client",client}};
        if(!active.isEmpty())j["capture"]=status(active);
        return j;
    }
    if(op=="policy_presets"){
        QFile f(":/ui/presets.json");
        if(!f.open(QIODevice::ReadOnly))throw fileFailure(f,"预设读取失败");
        return {{"presets",QJsonDocument::fromJson(f.readAll()).array()}};
    }
    if(op=="policy_get")return {{"next",state.configuration(client)}};
    if(op=="capture_validate" || op=="capture_configure" || op=="policy_validate" || op=="policy_set")
        return state.configure(client,op,a);
    if(op=="task_list" || op=="capture_list")return list(jobs,a,op);
    if(op=="task_status" || op=="capture_status")return status(required(a,"task_id"));
    if(op=="task_result" || op=="capture_result"){
        auto j=status(required(a,"task_id"));
        require(j["status"]!="running","任务仍在运行");
        if(j["status"]=="done" || (j["status"]=="cancelled" && j.contains("summary")))
            j["result"]=results::forClient(j);
        j.remove("summary");
        return j;
    }
    if(op=="archive_list")return list(archives,a,op);
    if(op=="archive_info")return get(archives,required(a,"archive_id"));
    if(op=="session_list")return list(sessions,a,op);
    if(op=="session_create")return state.saveSession(a);
    if(op=="session_update"){
        required(a,"session_id");
        return state.saveSession(a);
    }
    if(op=="session_add_evidence" || op=="session_result"){
        auto j=get(sessions,sid);
        if(op=="session_add_evidence"){
            const auto key=QFileInfo(reply).baseName();
            if(pending.contains(key))return {};
            for(const auto v:j.value("evidence").toArray()){
                const auto prior=v.toObject();
                if(prior["evidence_id"]==key)return prior;
            }
            auto aid=required(a,"archive_id");
            get(archives,aid);
            if(a.contains("task_id")){
                auto task=get(jobs,id);
                bool linked=task["archive_id"]==aid;
                for(auto row:task["parameters"].toObject()["inputs"].toArray())
                    if(row.toObject()["archive_id"]==aid)linked=true;
                require(linked,"任务与证据归档不匹配");
            }
            required(a,"conclusion");
            auto seq=number(a,"seq");
            require(seq && number(a,"last",seq)>=seq && number(a,"start_tick")<=number(a,"end_tick",UINT64_MAX),
                    "证据需要有效的起止包号及时间范围");
            return start(op,a,client,reply);
        }
        j["tasks"]=list(jobs,a,op);
        j["archives"]=list(archives,a,op);
        return j;
    }
    if(op.startsWith("chart_") || op=="view_show_charts"){
        if(op=="chart_get" || op=="chart_update")sid=required(a,"chart_id").section('.',0,0);
        auto session=get(sessions,sid);
        if(op=="chart_get")return charts::get(required(a,"chart_id"),archives);
        if(op=="chart_list")return charts::list(sid);
        if(op=="view_show_charts"){
            state.attend(charts::present(sid,a,archives));
            return {{"published",true},{"displayed",QJsonValue::Null},{"focus",state.focus()}};
        }
        require(op=="chart_create" || op=="chart_update","无效图表命令");
        require(pending.size()<32,"等待队列已满");
        charts::Inputs snapshot{session,archives,jobs,cache};
        auto p=std::make_shared<Progress>();
        auto future=QtConcurrent::run(&workers,[=]()->Result{
            Result r;
            try{r.data=charts::prepare(a,snapshot,*p);}
            catch(const Failure &e){r.error=e.text;}
            catch(...){r.error="图表解析失败";}
            return r;
        });
        pending.insert(uuid(),{p,future,reply,false,false,true});
        return {};
    }
    if(op.startsWith("view_")){
        if(a.contains("archive_id"))get(archives,a["archive_id"].toString());
        if(!id.isEmpty()){
            auto j=get(jobs,id);a["archive_id"]=j["archive_id"];
            if(!a.contains("seq"))a["seq"]=j["summary"].toObject()["first"];
        }
        if(!sid.isEmpty())get(sessions,sid);
        a["op"]=op;
        if(op=="view_screenshot"){
            if(QFile::exists(file("screenshot.request")))
                require(now()-read("screenshot.request").value("created").toDouble()>=4000,"已有截图请求排队，请稍后重试");
            write("screenshot.request",{{"id",reply.mid(4,36)},{"created",now()}});
            return {{"requested",true}};
        }
        state.attend(a);
        return {{"published",true},{"focus",state.focus()}};
    }
    return start(op,a,client,reply);
}
void Server::request(QString name){
    QString out="out/"+name;
    auto path="in/"+name;
    Json req;
    try{
        req=read(path);
        require(QFile::remove(file(path)),"无法领取请求");
        require(std::abs(now()-req["created"].toDouble())<30000,"请求已过期，请重试");
        QString op=required(req,"op"),client=required(req,"client");
        Json a=req["args"].toObject();
        bool record=op!="task_status" && op!="capture_status" && op!="engine_status" && !op.endsWith("_result");
        auto answer=dispatch(op,a,client,out);
        if(record){
            state.record(Json{{"time",now()},{"client",client},{"op",op},{"task_id",answer.value("task_id")},
                    {"archive_id",a.value("archive_id")},{"seq",a.value("seq")}});
        }
        if(!answer.isEmpty()){
            if(op.startsWith("manual_") || (op.startsWith("view_") && op!="view_screenshot"))publish();
            receipts.send(out,answer);
        }
    }catch(const Failure &e){
        QFile::remove(file(path));
        receipts.send(out,{{"error",e.text},{"op",req.value("op")}});
    }
}
void Server::poll(){
    auto started=clock.elapsed();
    static const QRegularExpression valid("^[0-9a-f-]{36}\\.json$");
    for(auto name:QDir(file("in")).entryList({"*.json"},QDir::Files,QDir::Time|QDir::Reversed))
        if(valid.match(name).hasMatch())request(name);
    receipts.retry();
    for(const auto &id:pending.keys()){
        if(!pending[id].future.isFinished())continue;
        auto task=pending.take(id);
        try{finish(id,task);}
        catch(const Failure &e){
            if(!task.reply.isEmpty())receipts.send(task.reply,{{"error",e.text}});
            else fprintf(stderr,"%s\n",qPrintable(e.text));
        }
    }
    state.flush();
    if(state.needsPublish(!pending.isEmpty()))publish();
    lastPollMs=clock.elapsed()-started;
}
}
