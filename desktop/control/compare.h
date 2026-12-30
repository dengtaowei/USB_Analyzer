#pragma once
#include "../traffic.h"
#include "../session.h"
#include <QtWidgets>

namespace scopeui {
class ControlCompare final:public QDialog {
    struct Side {
        uba::TrafficSnapshot report;
        QComboBox *hits;
        QTextBrowser *text;
        QLabel *name;
        QVector<uba::u64> packets;
        void show(int);
    };
    Side sides[2];
    QLineEdit *pattern;
    uba::control::Pattern last;
    QVector<QCheckBox*> fields;
    QPushButton *browse;
    QLabel *message;
    std::shared_ptr<uba::Session> replay;
    std::shared_ptr<uba::Traffic> analyzer;
    QTimer timer;
    uba::u64 source;
    void match();
    void poll();
public:
    ControlCompare(QWidget *,uba::TrafficSnapshot,const QString &,const uba::control::Record &);
    void readArchive(const QString &);
};
}
