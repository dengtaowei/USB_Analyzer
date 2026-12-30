#pragma once
#include "../agent.h"

namespace review {
struct ControlActions {
    QWidget *setup,*save;
    std::function<QJsonObject()> selected;
    std::function<void(quint64)> select,locate;
    std::function<QString(const QString &)> trigger;
    std::function<void(const QString &)> apply,saveImage;
    std::function<QJsonObject(const QString &)> preview;
    std::function<void(const QJsonObject &)> showPreview;
    void bind(Agent &)const;
};
}
