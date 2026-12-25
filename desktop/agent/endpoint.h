#pragma once
#include <QObject>
#include <QLocalServer>
#include <QJsonObject>
#include <QHash>
#include <functional>

namespace review {
// One bounded JSON request per connection. Keep transport out of the driver.
class Endpoint final : public QObject {
public:
    using Id = quint64;
    Endpoint();
    bool listen();
    void close();
    void reply(Id id, const QJsonObject &body);
    std::function<void(Id,const QJsonObject &)> received;
    std::function<void(Id)> cancelled;
private:
    void accept();
    QLocalServer server;
    QHash<Id,QLocalSocket*> clients;
    Id serial=0;
};
}
