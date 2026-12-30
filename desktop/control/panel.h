#pragma once
#include "../traffic.h"
#include <QtWidgets>

namespace scopeui {
class ControlPanel final:public QFrame {
    QPushButton *toggle,*next;
    QTextBrowser *body;
    std::optional<uba::control::Detail> current;
    uba::TrafficSnapshot report;
    QString archive;
public:
    ControlPanel();
    void display(uba::TrafficSnapshot,uba::u64 seq,QString path);
    void expand(){toggle->setChecked(true);}
    const auto &selection()const{return current;}
    std::function<void(uba::u64)> locate,select,trigger;
    QPushButton *setup,*save,*compare;
};
}
