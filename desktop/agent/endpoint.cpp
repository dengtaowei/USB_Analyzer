#include "endpoint.h"
#include <QCoreApplication>
#include <QLocalSocket>
#include <QJsonDocument>
#include <QTimer>
#include <QStandardPaths>

namespace review {
Endpoint::Endpoint() {
    server.setSocketOptions(QLocalServer::UserAccessOption);
    server.setMaxPendingConnections(4);
    connect(&server,&QLocalServer::newConnection,this,&Endpoint::accept);
}
bool Endpoint::listen() {
    QString name="UsbScope-UI-"+QString::number(QCoreApplication::applicationPid());
#ifdef Q_OS_LINUX
    const auto dir=QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if(dir.isEmpty())return false;
    name=dir+"/"+name;
    // A previous process with this PID may have exited without closing its socket.
    if(!server.isListening())QLocalServer::removeServer(name);
#endif
    return server.listen(name);
}
void Endpoint::close() {
    server.close();
    for (auto *s:clients.values()) s->abort();
    clients.clear();
}
void Endpoint::reply(Id id,const QJsonObject &body) {
    auto *s=clients.value(id);
    if (!s) return;
    s->write(QJsonDocument(body).toJson(QJsonDocument::Compact)+"\n");
    s->disconnectFromServer();
}
void Endpoint::accept() {
    constexpr int maxRequest=160*1024; // profile, previous profile guard and other controls
    while (auto s=server.nextPendingConnection()) {
        if (clients.size()>=8) { s->abort();s->deleteLater();continue; }
        const Id id=++serial;
        s->setParent(this);
        clients.insert(id,s);
        s->setReadBufferSize(maxRequest);
        connect(s,&QLocalSocket::disconnected,this,[this,id,s]{
            clients.remove(id);
            if (cancelled) cancelled(id);
            s->deleteLater();
        });
        auto read=[this,id,s]{
            if (s->property("used").toBool()) return;
            if (!s->canReadLine()) {
                if (s->bytesAvailable()>=maxRequest) s->abort();
                return;
            }
            s->setProperty("used",true);
            auto doc=QJsonDocument::fromJson(s->readLine());
            auto obj=doc.object();
            if (!obj.value("op").isString() || (obj.contains("value") && !obj.value("value").isString() && !obj.value("value").isArray())
                || (obj.contains("expect") && !obj.value("expect").isObject())
                || (obj.contains("guard") && !obj.value("guard").isObject())) {
                reply(id,{{"error","无效的 JSON 请求"}});
                return;
            }
            if (received) received(id,obj);
        };
        connect(s,&QLocalSocket::readyRead,this,read);
        QTimer::singleShot(6000,s,[s]{if(!s->property("used").toBool())s->abort();});
        read();
    }
}
}
