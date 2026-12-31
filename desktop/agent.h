#pragma once
#include "agent/endpoint.h"
#include "agent/observation.h"
#include "agent/journal.h"
#include <QElapsedTimer>
#include <QJsonArray>
#include <QLineEdit>
#include <functional>
#include <memory>

namespace review {
struct Plan {
    QString target,label,resultTarget;
    QJsonObject expected;
    QJsonObject defaults; // Only these checks may be replaced by a typed caller expectation.
    std::function<void()> apply;
    std::function<bool(const QJsonObject &)> settled;
    std::function<void()> prepare;
    std::function<QRect()> bounds;
    QPointer<QLineEdit> editor;
    QString input;
    bool requirePixels=false;
    int timeoutMs=12000;
};
using Factory=std::function<Plan(const QString &,const QJsonObject &)>;
inline void check(bool ok,const QString &message) { if(!ok)throw message; }

// The controller only knows widgets, states and action contracts. No USB or
// file format dependencies. The view adapter owns the command vocabulary.
class Agent final:public QObject {
public:
    explicit Agent(QWidget *owner);
    bool start();
    void disable();
    QString report() const {return journal.path()+"/index.html";}
    Controls controls;
    QMap<QString,Factory> commands;
    QMap<QString,std::function<Plan(const QJsonArray &,const QJsonObject &)>> arrayCommands;
    std::function<void(QJsonObject &)> inspect;
    std::function<QJsonObject()> status;
    std::function<void(QString)> announce;
private:
    struct Step {
        Endpoint::Id id;
        QJsonObject request;
        Observation before;
        QElapsedTimer clock;
        Plan plan;
        QString name;
        int settledAt=-1;
    };
    Endpoint server;
    Journal journal;
    QWidget *window,*highlight;
    std::unique_ptr<Step> current;
    int serial=0;
    void process(Endpoint::Id id,const QJsonObject &request);
    void later(int ms,std::function<void()> task);
    void type(int n);
    void settle();
    void finish(QString error={});
    void cancel();
    void validate(const QJsonObject &state) const;
    QString obstruction() const;
    QJsonObject info() const;
};
}
