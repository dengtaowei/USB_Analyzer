#pragma once
#include "../fileerror.h"
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

namespace uba::channel {
inline QString home(){
    auto path=qEnvironmentVariable("USB_SCOPE_HOME");
    return path.isEmpty()?QDir::home().filePath(".usb-scope"):QDir(path).absolutePath();
}
inline QString file(QString name){return QDir(home()).filePath(name);}
inline QString uuid(){return QUuid::createUuid().toString(QUuid::WithoutBraces);}
inline double now(){return double(QDateTime::currentMSecsSinceEpoch());}
inline QJsonObject read(QString path){
    QFile f(file(path));
    if(!f.open(QIODevice::ReadOnly))throw fileFailure(f,"引擎记录读取失败");
    auto doc=QJsonDocument::fromJson(f.readAll());
    require(doc.isObject(),"损坏的引擎记录 "+path);
    return doc.object();
}
inline void write(QString path,QJsonObject obj){
    QSaveFile f(file(path));
    auto bytes=QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if(!f.open(QIODevice::WriteOnly) || f.write(bytes)!=bytes.size() || !f.commit())
        throw fileFailure(f,"引擎记录保存失败");
}
}
