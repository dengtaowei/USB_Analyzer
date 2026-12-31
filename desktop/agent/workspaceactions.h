#pragma once
#include "../agent.h"
#include <QtWidgets>
namespace review {
struct WorkspaceActions {
    QPushButton *mode,*jump,*back,*original,*charts;
    QCheckBox *follow;
    QComboBox *sessions,*tasks,*evidence;
    std::function<QJsonObject()> state;
    void bind(Agent &)const;
};
}
