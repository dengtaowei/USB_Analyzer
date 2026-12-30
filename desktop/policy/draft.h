#pragma once
#include "../control/setup.h"
#include "../hardware.h"
#include <QJsonArray>

namespace uba::policy {
enum class Source { None, Setup, Data, Bus, Advanced };

// The two tables are projections of the same four priority slots. Only
// active conditions are compiled. Switching pages never commits a policy.
using Rules=std::array<QJsonObject,4>;
struct Draft {
    Source source=Source::None;
    Rules filters, triggers;
    QJsonObject options;
    QJsonArray steps;
    control::Pattern pattern;
    QString bus="reset";
    static constexpr int SetupPreMs=160,SetupPostMs=180;
    int pre=-1,post=-1;
    static Draft parse(const QString &json);
    void setSetup(const control::Pattern &);
    void addData(const Packet &);
    QString json(bool fs=false)const;
    QString summary()const;
};
QString compact(const QJsonObject &);
CapturePolicy compile(const QString &,bool fs);
}
