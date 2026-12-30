#include "management.h"
#include "../preview.h"
#include <QtConcurrent/QtConcurrentRun>

namespace scopeui {
using namespace uba;
PolicyManagement::PolicyManagement(){
    auto body=new QVBoxLayout(this);
    auto tools=new QHBoxLayout;
    auto read=new QPushButton("导入 JSON");
    auto paste=new QPushButton("粘贴 JSON");
    copy=new QPushButton("复制");save=new QPushButton("导出 JSON");
    for(auto b:{read,paste,copy,save})tools->addWidget(b);
    tools->addStretch();tools->addWidget(preview);
    body->addLayout(tools);
    copy->setEnabled(false);save->setEnabled(false);
    json->setReadOnly(true);body->addWidget(json,1);
    estimate->setWordWrap(true);estimate->setObjectName("hint");body->addWidget(estimate);
    connect(copy,&QPushButton::clicked,this,[this]{QApplication::clipboard()->setText(json->toPlainText());});
    connect(paste,&QPushButton::clicked,this,[this]{loadText(QApplication::clipboard()->text());});
    connect(read,&QPushButton::clicked,this,[this]{
        auto name=QFileDialog::getOpenFileName(this,"导入策略",{},"JSON (*.json)");
        if(name.isEmpty())return;
        QFile file(name);
        if(!file.open(QIODevice::ReadOnly) || file.size()>65536){
            QMessageBox::warning(this,"未导入","文件不可读或超过 64 KiB");return;
        }
        loadText(QString::fromUtf8(file.readAll()));
    });
    connect(save,&QPushButton::clicked,this,[this]{
        auto name=QFileDialog::getSaveFileName(this,"导出采集策略","policy.json","JSON (*.json)");
        if(name.isEmpty())return;
        QSaveFile file(name);
        const auto bytes=json->toPlainText().toUtf8();
        if(!file.open(QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.commit())
            QMessageBox::warning(this,"未导出",file.errorString());
    });
    connect(preview,&QPushButton::clicked,this,&PolicyManagement::runPreview);
}
void PolicyManagement::loadText(const QString &raw){
    try{load(raw);}
    catch(const Failure &e){QMessageBox::warning(this,"未导入，草稿保持不变",e.text);}
}
PolicyManagement::~PolicyManagement(){if(cancel)*cancel=true;}
void PolicyManagement::bind(std::shared_ptr<const Session> file,const Stats &info){
    archive=std::move(file);stats=info;invalidate();
}
void PolicyManagement::invalidate(){
    if(cancel)*cancel=true;
    cancel.reset();outcome={};
    const bool raw=archive && stats.version==1 && stats.last;
    preview->setEnabled(raw && !text.isEmpty());
    estimate->setText(raw?"预演按当前草稿估算包记录大小和 DATA 规则命中次数。":
        "打开完整 RAW 归档可预演记录大小。SETUP 字段匹配可在触发条件页预览。");
}
void PolicyManagement::updatePolicy(const QString &value){
    if(text==value)return;
    text=value;invalidate();
    copy->setEnabled(!text.isEmpty());save->setEnabled(!text.isEmpty());
    json->setPlainText(text.isEmpty()?QString():QString::fromUtf8(QJsonDocument::fromJson(text.toUtf8()).toJson()));
}
void PolicyManagement::runPreview(){
    if(cancel || !archive || text.isEmpty())return;
    outcome={};
    auto token=cancel=std::make_shared<std::atomic<bool>>(false);
    auto task=new QFutureWatcher<QJsonObject>(this);
    connect(task,&QFutureWatcher<QJsonObject>::finished,this,[this,task,token]{
        task->deleteLater();
        if(*token)return;
        outcome=task->result();
        estimate->setText(previewText(outcome));
        cancel.reset();preview->setEnabled(true);
    });
    estimate->setText("正在逐页预演…");preview->setEnabled(false);
    task->setFuture(QtConcurrent::run([file=archive,info=stats,policy=text,token]{
        try{return previewPolicy(*file,info,CapturePolicy::fromJson(policy),token.get());}
        catch(const Failure &e){return QJsonObject{{"error",e.text}};}
        catch(...){return QJsonObject{{"error","预演失败，请检查文件"}};}
    }));
}
}
