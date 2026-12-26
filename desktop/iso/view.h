#pragma once
#include "iso.h"
#include <QtWidgets>
#include <functional>

namespace scopeui {
class EventModel;
class Series;
class StreamView final:public QWidget {
public:
    explicit StreamView(QWidget *owner=nullptr);
    void display(uba::iso::Snapshot data,bool finished);
    void status(QJsonObject &s) const;
    std::function<void(uba::u64)> locate;
    std::function<void(const QVector<uba::iso::Format>&)> replay;
    QComboBox *choose=new QComboBox;
    QComboBox *metric=new QComboBox;
    QCheckBox *warnings=new QCheckBox("只看提示");
    QPushButton *jump=new QPushButton("定位原始包");
    QTableView *table=new QTableView;
private:
    uba::iso::Snapshot report;
    bool complete=false;
    QLabel *headline=new QLabel,*count=new QLabel;
    QTextBrowser *stats=new QTextBrowser;
    QPushButton *exportBtn=new QPushButton("导出 JSON"), *profile=new QPushButton("指定端点…");
    EventModel *model;
    Series *series;
    const uba::iso::Stream *stream()const;
    void updateRows(bool retain);
    void focusEvent();
};
}
