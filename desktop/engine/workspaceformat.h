#pragma once
#include "channel.h"

// Shared disk contract. schema_version describes the format, revision pairs a
// history checkpoint with its much smaller, independently published activity.
namespace uba::workspace {
inline constexpr int schemaVersion=1;
inline const QString historyPath="workspace.json";
inline const QString activityPath="activity.json";
inline QString chartPath(QString sid){return "charts/"+sid+".json";}
inline QJsonObject document(QJsonObject body){
    body["schema_version"]=schemaVersion;
    return body;
}
inline QJsonObject readDocument(QString path){
    auto body=channel::read(path);
    // Pre-versioned snapshots have the same payload. Never rewrite an
    // unknown future version as though it were the current format.
    if(body.contains("schema_version"))
        require(body.take("schema_version")==schemaVersion,"不支持的工作台文件版本 "+path);
    return body;
}
inline QJsonObject readCharts(QString sid){
    const auto path=chartPath(sid);
    if(!QFile::exists(channel::file(path)))return {{"session_id",sid},{"layout","stack"}};
    auto book=readDocument(path);
    require(book.value("session_id")==sid && book.value("charts").isObject() &&
            book.value("order").isArray(),"会话图表索引不匹配");
    return book;
}
inline bool sameRevision(const QJsonObject &history,const QJsonObject &live){
    return !history.value("revision").toString().isEmpty() && history.value("revision")==live.value("revision");
}
}
