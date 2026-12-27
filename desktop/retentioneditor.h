#pragma once
#include "protocol.h"
#include <QtWidgets>

class RetentionEditor final : public QFrame {
public:
    RetentionEditor();
    void begin(const QString &json);
    void addTrigger(const uba::Packet &);
    QString draft() const;
    QPushButton *apply=new QPushButton("应用过滤");
    QComboBox *period=new QComboBox;
    std::function<void()> changed;
private:
    QCheckBox *sof,*lpm,*in,*ping;
    QSpinBox *address;
    QTableWidget *table;
    QLabel *hint;
    QJsonObject original;
    bool loading=false;
    void load(int row,const QJsonObject &);
    void refresh();
};
