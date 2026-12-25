#pragma once
#include <QImage>
#include <QJsonObject>
#include <QPointer>
#include <QMap>
#include <QWidget>

namespace review {
using Controls=QMap<QString,QPointer<QWidget>>;
struct Observation {
    QJsonObject state,controls;
    QImage frame;
    QByteArray png() const;
};
Observation observe(QWidget *window,const Controls &controls,const QJsonObject &state);
QStringList mismatches(const QJsonObject &actual,const QJsonObject &expected);
QJsonObject compare(const Observation &before,const Observation &after,const QString &target,
                    bool mustChange,QStringList &failures);
}
