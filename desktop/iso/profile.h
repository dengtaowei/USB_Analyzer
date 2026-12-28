#pragma once
#include "format.h"
#include "../failure.h"
#include <QJsonArray>
#include <QVector>

namespace uba::iso {
QVector<Format> readProfile(const QString &path);
QVector<Format> parseProfile(const QJsonArray &array);
QJsonArray profileJson(const QVector<Format> &formats);
}
