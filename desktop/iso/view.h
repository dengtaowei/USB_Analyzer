#pragma once
#include "iso.h"
#include "wave.h"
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
    QComboBox *choose=new QComboBox;
    QComboBox *metric=new QComboBox;
    QCheckBox *warnings=new QCheckBox("只看提示");
    QPushButton *jump=new QPushButton("定位原始包");
    QPushButton *profile=new QPushButton("指定端点…");
    Wave *wave=new Wave(this);
    void highlight(const uba::Packet &);
    QTableView *table=new QTableView;
private:
    uba::iso::Snapshot report;
    bool complete=false;
    uba::u64 selectedData=0;
    QLabel *headline=new QLabel,*count=new QLabel;
    QTextBrowser *stats=new QTextBrowser;
    QPushButton *exportBtn=new QPushButton("导出 JSON");
    EventModel *model;
    Series *series;
    const uba::iso::Stream *stream()const;
    void updateRows(bool retain);
    void focusEvent();
};
}
