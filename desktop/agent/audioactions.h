#pragma once
#include "../iso/audioaction.h"

namespace review {
scopeui::AudioAction audioAction(const QString &name,const QString &value,
                                 const QJsonObject &state,QJsonObject &expected);
}
