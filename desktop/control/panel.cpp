#include "panel.h"
#include "compare.h"
#include "evidence.h"

namespace scopeui {
using namespace uba;
ControlPanel::ControlPanel(){
    setObjectName("detail");
    auto outer=new QVBoxLayout(this);
    outer->setContentsMargins(10,6,10,6);outer->setSpacing(3);
    auto bar=new QHBoxLayout;
    toggle=new QPushButton;toggle->setCheckable(true);toggle->setChecked(true);toggle->setObjectName("link");
    bar->addWidget(toggle);bar->addStretch();
    next=new QPushButton("下一笔");setup=new QPushButton("按 SETUP 字段触发");
    compare=new QPushButton("对比归档");save=new QPushButton("导出 PNG");
    for(auto b:{next,setup,compare,save})bar->addWidget(b);
    outer->addLayout(bar);
    body=new QTextBrowser;body->setOpenLinks(false);body->setMinimumHeight(183);
    outer->addWidget(body,1);
    connect(body,&QTextBrowser::anchorClicked,this,[this](QUrl link){
        if(locate && link.scheme()=="packet")locate(link.path().toULongLong());
    });
    auto change=[this](bool open){
        body->setVisible(open);toggle->setText(open?"▾  控制传输详情":"▸  控制传输详情");
        setMaximumHeight(open?QWIDGETSIZE_MAX:52);
    };
    change(true);
    connect(toggle,&QPushButton::toggled,this,change);
    connect(next,&QPushButton::clicked,this,[this]{if(current && current->next && select)select(current->next->seq);});
    connect(setup,&QPushButton::clicked,this,[this]{if(current && trigger)trigger(current->row.seq);});
    connect(compare,&QPushButton::clicked,this,[this]{
        if(!current)return;
        ControlCompare dialog(this,report,archive,current->row);dialog.exec();
    });
    connect(save,&QPushButton::clicked,this,[this]{
        if(!current)return;
        auto name=QFileDialog::getSaveFileName(this,"导出证据（使用新文件名）",
            QString("control-%1.png").arg(current->row.seq),"PNG (*.png)");
        if(name.isEmpty())return;
        if(!name.endsWith(".png",Qt::CaseInsensitive))name+=".png";
        try{exportEvidence(*current,archive,name);}
        catch(const Failure &e){QMessageBox::warning(this,"未导出",e.text);}
    });
}
void ControlPanel::display(TrafficSnapshot s,u64 seq,QString path){
    if(report==s && current && current->row.first==seq)return;
    current.reset();report=std::move(s);archive=std::move(path);
    setVisible(report && seq);
    if(!report || !seq)return;
    try{
        current=control::detail(*report,seq);
        body->setHtml(evidenceHtml(*current));
    }catch(const Failure &e){body->setPlainText(e.text);}
    next->setEnabled(current && current->next.has_value());
    for(auto b:{setup,compare,save})b->setEnabled(bool(current));
}
}
