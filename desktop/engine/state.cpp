#include "state.h"
#include "archive.h"
#include "workspaceformat.h"

namespace uba::engine {
using namespace channel;
using namespace workspace;
namespace {
Json selected(Json focus){
    focus["revision"]=uuid();
    return focus;
}
Json merge(Json target,const Json &patch){
    for(auto i=patch.begin();i!=patch.end();++i)target[i.key()]=i.value();
    return target;
}
}
EngineState::EngineState(){
    clock.start();
    Json state;
    if(QFile::exists(file(historyPath)))state=readDocument(historyPath);
    if(QFile::exists(file(activityPath))){
        const auto live=readDocument(activityPath);
        if(sameRevision(state,live))
            for(const auto key:{"manual","focus","log"})state[key]=live[key];
    }
    Records restored;
    restored.sessions=state["sessions"].toObject();
    restored.archives=state["archives"].toObject();
    restored.jobs=state["tasks"].toObject();
    restored.configs=state["configs"].toObject();
    restored.focus=state["focus"].toObject();
    log=state["log"].toArray();
    manual=state["manual"].toBool();
    for(auto id:restored.jobs.keys()){
        auto job=restored.jobs.value(id).toObject();
        if(job["status"]=="running"){
            job["status"]="failed";job["error"]="引擎中断，请检查归档或 .partial 文件后重新提交";
            restored.jobs[id]=job;
        }
    }
    commit(restored);
}
Json EngineState::metrics()const{
    return {{"history_bytes",double(historyBytes)},{"history_write_ms",double(historyMs)}};
}
void EngineState::commit(Records next){
    const auto started=clock.elapsed();
    const auto version=uuid();
    write(historyPath,document({{"revision",version},{"archives",next.archives},{"sessions",next.sessions},
        {"tasks",next.jobs},{"configs",next.configs},{"active",next.active},{"manual",manual},
        {"connections",connections},{"focus",next.focus},{"log",log},{"updated",now()}}));
    current=std::move(next);
    revision=version;
    historyMs=clock.elapsed()-started;
    historyBytes=QFileInfo(file(historyPath)).size();
    dirty=false;changed=true;
}
Json EngineState::saveSession(Json args){
    auto sid=args.value("session_id").toString();
    if(sid.isEmpty()){
        required(args,"goal");
        sid=uuid();args["session_id"]=sid;args["created"]=now();
    }else{
        require(current.sessions.contains(sid),"记录不存在 "+sid);
        args=merge(current.sessions.value(sid).toObject(),args);
    }
    auto next=current;
    next.sessions[sid]=args;
    next.focus=selected({{"session_id",sid}});
    commit(next);
    return args;
}
Json EngineState::appendEvidence(QString key,Json evidence){
    const auto sid=required(evidence,"session_id");
    require(current.sessions.contains(sid),"记录不存在 "+sid);
    // Merge with the latest session, not the worker's pre-validation snapshot.
    auto session=current.sessions.value(sid).toObject();
    auto items=session.value("evidence").toArray();
    evidence["evidence_id"]=key;evidence["created"]=now();
    items.append(evidence);session["evidence"]=items;
    auto next=current;
    next.sessions[sid]=session;
    next.focus=selected(evidence);
    commit(next);
    return evidence;
}
Json EngineState::configure(QString client,QString op,Json args){
    auto cfg=merge({{"duration_ms",1000},{"speed","HS"},{"mode","RAW"}},configuration(client));
    if(op.startsWith("policy_"))args["mode"]="FILTER";
    if(args.value("mode")=="RAW" && !args.contains("policy"))cfg.remove("policy");
    cfg=merge(cfg,args);
    auto validated=policy(cfg);
    if(op=="capture_configure" || op=="policy_set"){
        auto next=current;
        next.configs[client]=cfg;
        commit(next);
    }
    return {{"valid",true},{"validation_scope","local"},{"configuration",cfg},
            {"trigger",validated.triggers()},{"max_ms",validated.maxMs()}};
}
void EngineState::beginTask(Json job,bool capture){
    const auto id=required(job,"task_id");
    auto next=current;
    next.jobs[id]=job;
    if(capture)next.active=id;
    next.focus=selected({{"session_id",job["session_id"]},{"task_id",id}});
    commit(next);
}
void EngineState::completeTask(Json job,Json archive,Json focus){
    // A completed worker cannot be rolled back or re-run. Preserve its outcome
    // in memory and retry the checkpoint independently of incoming commands.
    const auto id=required(job,"task_id");
    if(current.active==id)current.active.clear();
    if(!archive.isEmpty())current.archives[required(archive,"archive_id")]=archive;
    current.jobs[id]=job;
    if(!focus.isEmpty())attend(focus);
    dirty=true;
}
void EngineState::markCancelled(QString id){
    auto job=current.jobs.value(id).toObject();
    job["cancel_requested"]=true;
    current.jobs[id]=job;
}
void EngineState::setManual(bool enabled){
    if(enabled)connections={};
    manual=enabled;changed=true;
}
void EngineState::selectDevice(QString client,QString id){
    if(id.isEmpty())connections.remove(client);
    else connections[client]=id;
    changed=true;
}
void EngineState::attend(Json j){current.focus=selected(j);changed=true;}
void EngineState::record(Json event){
    log.append(event);
    while(log.size()>160)log.removeFirst();
    changed=true;
}
void EngineState::flush(){
    if(!dirty || clock.elapsed()<nextSave)return;
    nextSave=clock.elapsed()+250;
    commit(current);
    nextSave=0;
}
bool EngineState::needsPublish(bool running)const{
    return changed || (running && clock.elapsed()-lastPublish>=250);
}
void EngineState::publish(Json progress){
    write(activityPath,document({{"revision",revision},{"updated",now()},{"progress",progress},{"manual",manual},
        {"connections",connections},{"active",current.active},{"focus",current.focus},{"log",log}}));
    lastPublish=clock.elapsed();changed=false;
}
}
