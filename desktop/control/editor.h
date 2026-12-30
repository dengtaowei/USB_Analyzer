#pragma once
#include "../traffic.h"
#include <QtWidgets>

namespace scopeui {
// Field editor only. Timing, policy validation and I/O belong to the policy page.
class SetupEditor final:public QWidget {
    using Pattern=uba::control::Pattern;
    Pattern draft;
    uba::TrafficSnapshot report;
    std::optional<uba::control::Record> source;
    struct Field {
        QCheckBox *match;
        QSpinBox *value;
        QCheckBox *low=nullptr,*high=nullptr;
    };
    std::array<Field,5> fields;
    QSpinBox *address;
    QLabel *direction,*request,*notice,*origin;
    QLineEdit *wire;
    QPushButton *jump;
    QComboBox *hits;
    QTimer delay;
    bool loading=false,previewPending=false;
    QString error;
    quint64 revision=0;
    void load(const Pattern &,bool typing=false);
    void refresh(bool typing=false);
    void preview();
    void showEvent(QShowEvent *e)override;
public:
    SetupEditor();
    void begin(const Pattern &,uba::TrafficSnapshot,std::optional<uba::control::Record> source={});
    Pattern pattern()const;
    std::function<void(uba::u64)> locate;
    std::function<void()> changed;
};
}
