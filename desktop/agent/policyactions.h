#pragma once
#include "../agent.h"
#include <QtWidgets>

namespace review {
struct PolicyActions {
    QPushButton *open,*apply,*cancel,*preview,*back;
    QLabel *estimate;
    QVector<QAbstractButton *> tabs;
    QComboBox *kind,*event,*presets;
    std::function<int()> page;
    std::function<QJsonObject()> previewResult;
    std::function<QString()> hardware,preset,draft,draftError;
    std::function<void(const QString&)> submit;
    void describe(QJsonObject &)const;
    void bind(Agent &)const;
};
}
