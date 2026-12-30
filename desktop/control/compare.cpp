#include "compare.h"
#include "evidence.h"
#include "../session.h"

namespace scopeui {
using namespace uba;
void ControlCompare::Side::show(int index){
    if(index<0){text->clear();return;}
    try{text->setHtml(evidenceHtml(control::detail(*report,packets.at(index)),false));}
    catch(const Failure &e){text->setPlainText(e.text);}
}
ControlCompare::ControlCompare(QWidget *parent,TrafficSnapshot first,const QString &path,const control::Record &r)
    :QDialog(parent),source(r.seq){
    setWindowTitle("对比控制传输");setObjectName("root");resize(1260,660);
    auto body=new QVBoxLayout(this);
    auto bar=new QHBoxLayout;
    pattern=new QLineEdit(control::Pattern{r.fields}.text());pattern->setObjectName("expr");
    browse=new QPushButton("打开另一份归档…");
    browse->setAutoDefault(false);
    auto refresh=new QPushButton("匹配");refresh->setObjectName("go");
    bar->addWidget(new QLabel("EP0 · 不限地址"));bar->addWidget(pattern,1);
    bar->addWidget(new QLabel("用 ?? 忽略任意字节"));bar->addWidget(refresh);bar->addWidget(browse);
    body->addLayout(bar);
    auto masks=new QHBoxLayout;
    masks->addWidget(new QLabel("匹配字段"));
    for(QString key:{"bmRequestType","bRequest","wValue","wIndex","wLength"}){
        auto option=new QCheckBox(key);
        const auto bits=control::Pattern::fieldMask(fields.size());
        fields<<option;masks->addWidget(option);
        connect(option,&QCheckBox::clicked,this,[this,bits](bool checked){
            if(checked)last.enabled|=bits;else last.enabled&=~bits;
            pattern->setText(last.text());match();
        });
    }
    masks->addStretch();body->addLayout(masks);
    message=new QLabel;message->setObjectName("hint");body->addWidget(message);
    auto columns=new QHBoxLayout;
    for(auto &side:sides){
        auto column=new QVBoxLayout;
        auto head=new QHBoxLayout;
        side.name=new QLabel("等待归档");side.name->setObjectName("title");
        side.hits=new QComboBox;
        side.hits->setMinimumContentsLength(24);
        side.hits->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        head->addWidget(side.name,1);head->addWidget(side.hits);
        column->addLayout(head);side.text=new QTextBrowser;
        column->addWidget(side.text);columns->addLayout(column,1);
        connect(side.hits,qOverload<int>(&QComboBox::currentIndexChanged),this,[&side](int i){side.show(i);});
    }
    body->addLayout(columns,1);
    sides[0].report=std::move(first);sides[0].name->setText(QFileInfo(path).fileName());
    connect(refresh,&QPushButton::clicked,this,&ControlCompare::match);
    connect(pattern,&QLineEdit::returnPressed,this,&ControlCompare::match);
    connect(pattern,&QLineEdit::textEdited,this,[this]{message->setText("条件已修改，按回车或点击匹配更新两侧结果");});
    connect(browse,&QPushButton::clicked,this,[this]{
        auto file=QFileDialog::getOpenFileName(this,"选择对比归档",{},"USB Scope (*.uba)");
        if(!file.isEmpty())readArchive(file);
    });
    timer.setInterval(35);
    connect(&timer,&QTimer::timeout,this,&ControlCompare::poll);
    match();
}
void ControlCompare::readArchive(const QString &path){
    if(replay)return;
    analyzer=std::make_shared<Traffic>();
    replay=std::make_shared<Session>(Job{path},Sinks{analyzer});
    browse->setEnabled(false);message->setText("正在分析对比归档…");timer.start();
}
void ControlCompare::poll(){
    Update u;
    if(!replay->take(u) || !u.finished)return;
    timer.stop();browse->setEnabled(true);
    auto read=std::move(replay);
    if(!u.error.isEmpty() || !u.stats.last || !analyzer->latest()){
        message->setText("对比归档读取失败 · "+u.error+u.analysisWarnings.join(" · "));return;
    }
    sides[1].name->setText(QFileInfo(read->job.path).fileName());
    sides[1].report=analyzer->latest();match();
}
void ControlCompare::match(){
    try{
        const auto p=control::Pattern::parse(pattern->text());
        // Keep hidden bytes available when a field is toggled back on.
        auto bytes=last.fields.bytes();
        const auto input=p.fields.bytes();
        for(int i=0;i<8;++i)if(p.enabled&(1<<i))bytes[i]=input[i];
        last={control::Fields::decode(bytes),p.enabled};
        for(int i=0;i<fields.size();++i){
            const auto mask=control::Pattern::fieldMask(i);
            fields[i]->setTristate(false);
            fields[i]->setCheckState((mask&p.enabled)==mask?Qt::Checked:
                                     (mask&p.enabled)?Qt::PartiallyChecked:Qt::Unchecked);
        }
        for(auto &s:sides)if(s.report){
            QSignalBlocker block(s.hits);
            s.hits->clear();s.packets=control::matches(*s.report,p);
            int selected=0;
            for(int i=0;i<s.packets.size();++i){
                auto seq=s.packets.at(i);
                s.hits->addItem(QString("%1 / %2   ·   DATA0 #%3").arg(i+1).arg(s.packets.size()).arg(seq));
                if(&s==sides && seq==source)selected=i;
            }
            if(s.packets.isEmpty())s.text->setPlainText("当前归档无匹配请求");
            else{s.hits->setCurrentIndex(selected);s.show(selected);}
        }
        message->setText("按线上字节匹配 · 两侧可独立选择命中次数，包号仅在各自归档内有效");
    }catch(const Failure &e){message->setText(e.text);}
}
}
