#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QVector>

namespace scopeui {
struct WorkspaceSnapshot {
    QJsonObject sessions,archives,tasks,connections,focus;
    QJsonArray log;
    QString active;
    bool manual=false;
};
struct ChartView {
    bool columns=false;
    QVector<QJsonObject> charts;
};
// Read-only boundary for the desktop. Revisions, file names, cache stamps
// and merging live updates are not part of the widget API.
class WorkspaceReader {
    using Stamp=QPair<qint64,qint64>;
    Stamp historyStamp,liveStamp;
    QJsonObject history;
    WorkspaceSnapshot current;
public:
    enum class Change {Unavailable,Unchanged,Activity,History};
    Change refresh();
    const WorkspaceSnapshot &snapshot()const{return current;}
    bool hasCharts(QString sid)const;
    ChartView charts(QString sid,bool published)const;
};
}
