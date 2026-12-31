#include "reader.h"
#include "../engine/workspaceformat.h"

namespace scopeui {
using namespace uba::workspace;
using uba::channel::file;
using uba::require;
WorkspaceReader::Change WorkspaceReader::refresh(){
    const QFileInfo main(file(historyPath)),runtime(file(activityPath));
    if(!main.exists()){
        history={};current={};
        return Change::Unavailable;
    }
    const Stamp stamp{main.lastModified().toMSecsSinceEpoch(),main.size()};
    const Stamp pulse{runtime.lastModified().toMSecsSinceEpoch(),runtime.size()};
    if(stamp==historyStamp && pulse==liveStamp && !history.isEmpty())return Change::Unchanged;

    const auto live=runtime.exists()?readDocument(activityPath):QJsonObject{};
    bool changed=history.isEmpty() || stamp!=historyStamp || (!live.isEmpty() && !sameRevision(history,live));
    auto next=changed?readDocument(historyPath):history;
    require(!next.value("revision").toString().isEmpty() && next.value("sessions").isObject() &&
            next.value("tasks").isObject() && next.value("archives").isObject(),"工作台历史记录不完整");
    const auto &status=sameRevision(next,live)?live:next;
    WorkspaceSnapshot result;
    result.sessions=next.value("sessions").toObject();
    result.archives=next.value("archives").toObject();
    result.tasks=next.value("tasks").toObject();
    result.focus=status.value("focus").toObject();
    result.connections=status.value("connections").toObject();
    result.active=status.value("active").toString();
    result.manual=status.value("manual").toBool();
    result.log=status.value("log").toArray();
    const auto progress=status.value("progress").toObject();
    for(auto it=progress.begin();it!=progress.end();++it){
        if(!result.tasks.contains(it.key()))continue;
        auto row=result.tasks.value(it.key()).toObject();
        const auto update=it.value().toObject();
        for(auto key:{"live","progress","stopping"})if(update.contains(key))row[key]=update.value(key);
        result.tasks[it.key()]=row;
    }
    history=next;current=std::move(result);
    historyStamp=stamp;liveStamp=pulse;
    return changed?Change::History:Change::Activity;
}
bool WorkspaceReader::hasCharts(QString sid)const{
    return current.sessions.contains(sid) && QFile::exists(file(chartPath(sid)));
}
ChartView WorkspaceReader::charts(QString sid,bool published)const{
    if(sid.isEmpty())return {};
    require(current.sessions.contains(sid),"找不到工作台会话");
    const auto book=readCharts(sid);
    auto visible=book.value("visible").toArray();
    const auto order=book.value("order").toArray();
    if(visible.isEmpty() || !published)for(auto id:order)if(!visible.contains(id))visible.append(id);
    ChartView view;
    view.columns=book["layout"]=="columns";
    const auto records=book["charts"].toObject();
    for(auto id:visible){
        auto chart=records.value(id.toString()).toObject();
        require(chart.value("session_id")==sid && chart.value("chart_id")==id &&
                chart.value("series").isArray() && chart.value("spec").isObject(),"会话图表内容不匹配");
        view.charts.append(chart);
    }
    return view;
}
}
