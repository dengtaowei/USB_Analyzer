#pragma once
#include "../packetview.h"
#include "../session.h"

namespace scopeui {
class EvidencePackets final: public QWidget {
    PacketTable model;
    std::shared_ptr<uba::Session> session;
    QJsonObject indexed;
    QTableView *table=new QTableView;
    QPlainTextEdit *detail=new QPlainTextEdit;
    QLineEdit *search=new QLineEdit,*position=new QLineEdit;
    QLabel *label=new QLabel,*source=new QLabel;
    QPushButton *previous=new QPushButton("‹"),*next=new QPushButton("›");
    QString archive,error;
    int page=0,generation=0;
    bool busy=false;
    u64 target=0,last=0;
    void showPage(int index,double ms=-1);
    void select();
    void filter();
    void fail(QString);
public:
    QPushButton *back=new QPushButton("‹  返回分析");
    EvidencePackets();
    void reset();
    void open(QJsonObject info,u64 seq,u64 end);
    QJsonObject state()const;
};
}
