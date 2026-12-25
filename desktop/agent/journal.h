#pragma once
#include <QJsonObject>
#include <QStringList>

namespace review {
class Journal {
public:
    bool open();
    QString path() const {return root;}
    bool append(const QJsonObject &report,const QByteArray &before,const QByteArray &after);
private:
    QString root;
    QStringList entries;
};
}
