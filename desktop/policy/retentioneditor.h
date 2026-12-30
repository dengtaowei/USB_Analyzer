#pragma once
#include "draft.h"
#include <QtWidgets>

namespace scopeui {
class RuleTable final:public QTableWidget {
    const bool trigger;
    void load(int row,const QJsonObject &);
public:
    explicit RuleTable(bool trigger);
    void begin(const uba::policy::Rules &);
    uba::policy::Rules rules()const;
    bool active(int row)const;
    void reserve(int row,bool taken);
    std::function<void()> changed;
};

class RetentionEditor final:public QWidget {
    QCheckBox *sof,*lpm,*in,*ping;
    QSpinBox *address;
    QComboBox *period=new QComboBox;
    void refresh();
public:
    RetentionEditor();
    RuleTable *table=new RuleTable(false);
    void begin(const uba::policy::Draft &);
    void write(uba::policy::Draft &)const;
    std::function<void()> changed;
};
}
