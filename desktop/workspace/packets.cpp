#include "packets.h"
#include <QtConcurrentRun>

namespace scopeui {
namespace {
bool unchanged(const QJsonObject &info){
    const QFileInfo f(info["local_path"].toString());
    return f.isFile() && f.size()==qint64(info["size"].toDouble()) &&
        f.lastModified().toMSecsSinceEpoch()==qint64(info["modified"].toDouble());
}
}
EvidencePackets::EvidencePackets(){
    auto column=new QVBoxLayout(this);
    auto tools=new QHBoxLayout;
    column->addLayout(tools);
    tools->addWidget(back);tools->addWidget(label,1);tools->addWidget(previous);tools->addWidget(next);
    search->setPlaceholderText("本页过滤  token=IN  或  data=21:09");
    position->setPlaceholderText("包号 或 12.5ms");
    tools->addWidget(search,2);tools->addWidget(position);
    table->setModel(&model);
    model.filter.hideSof=false;
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(7,QHeaderView::Stretch);
    for(int i=0;i<9;++i)if(i!=7)table->setColumnWidth(i,i<3?109:72);
    auto split=new QSplitter(Qt::Vertical);
    split->addWidget(table);split->addWidget(detail);column->addWidget(split);
    source->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    source->setTextFormat(Qt::PlainText);
    column->addWidget(source);
    split->setStretchFactor(0,4);split->setStretchFactor(1,1);
    detail->setReadOnly(true);
    detail->setFont(Theme::fixedFont(10));
    connect(table->selectionModel(),&QItemSelectionModel::currentRowChanged,this,[this](QModelIndex i){
        if(!i.isValid() || i.row()>=model.rowCount())return;
        auto &p=model.row(i.row());
        auto line=QString("#%1   %2    %3    %4    tick %5    token #%6\n%7\n%8")
            .arg(p.seq).arg(pidName(p.pid),p.summary(),p.status()).arg(p.tick).arg(p.tokenSeq)
            .arg(p.isSetup()?p.request():QString(),QString::fromLatin1(p.raw.toHex(' ')).toUpper());
        if(p.original)line+=QString("  … 省略 %1 B …  %2").arg(p.omittedPayload()).arg(QString::fromLatin1(p.suffix.toHex(' ')));
        detail->setPlainText(line);
    });
    connect(search,&QLineEdit::returnPressed,this,[this]{filter();});
    connect(position,&QLineEdit::returnPressed,this,[this]{
        if(!session || busy)return;
        QString s=position->text().trimmed();bool ok=false;
        target=last=0;
        if(s.endsWith("ms")){
            auto ms=s.chopped(2).toDouble(&ok);
            if(ok && ms>=0 && ms<=1e12){showPage(0,ms);return;}
        }else{
            target=s.toULongLong(&ok);
            if(ok && target){showPage(session->pageFor(target));return;}
        }
        fail("请输入包号或毫秒数");
    });
    for(auto b:{previous,next})connect(b,&QPushButton::clicked,this,[=]{
        if(session && !busy){target=last=0;showPage(page+(b==previous?-1:1));}
    });
}
void EvidencePackets::fail(QString s){
    busy=false;error=s;label->setText(s);label->setToolTip(s);
}
void EvidencePackets::filter(){
    try{
        Filter f;f.hideSof=false;f.parse(search->text());
        model.filter=f;model.rebuild();target=last=0;select();
    }catch(const Failure &e){fail(e.text);}
}
void EvidencePackets::select(){
    busy=false;error.clear();
    previous->setEnabled(page>0);next->setEnabled(session && page+1<session->pages());
    label->setText(QString("第 %1 / %2 页  ·  %3 包").arg(page+1).arg(session?session->pages():0).arg(model.rowCount()));
    int i=0;
    while(i<model.rowCount() && model.row(i).seq<target)++i;
    if(target && (i==model.rowCount() || model.row(i).seq!=target)){fail("原始包不存在或被过滤");return;}
    if(i==model.rowCount()){detail->clear();return;}
    if(target && last>target)label->setText(label->text()+QString("    #%1 – #%2").arg(target).arg(last));
    auto index=model.index(i,0);
    table->setCurrentIndex(index);
    int end=i;
    while(end+1<model.rowCount() && model.row(end+1).seq<=last)++end;
    table->selectionModel()->select(QItemSelection(index,model.index(end,8)),QItemSelectionModel::ClearAndSelect);
    table->scrollTo(index,QAbstractItemView::PositionAtCenter);
}
void EvidencePackets::showPage(int index,double ms){
    auto s=session;
    if(!s || indexed.isEmpty())return;
    if(index<0 || index>=s->pages()){fail("归档中没有该页");return;}
    const auto identity=indexed;
    int serial=++generation;
    busy=true;label->setText("读取原始包…");
    struct Read {int page;QVector<Packet> rows;u64 seq=0;QString error;};
    auto watcher=new QFutureWatcher<Read>(this);
    auto hz=model.hz;
    connect(watcher,&QFutureWatcher<Read>::finished,this,[=]{
        watcher->deleteLater();
        if(serial!=generation)return;
        auto r=watcher->result();
        if(!r.error.isEmpty()){fail(r.error);return;}
        page=r.page;
        if(ms>=0)target=r.seq;
        model.replace(std::move(r.rows),s->trailingNak(page));select();
    });
    watcher->setFuture(QtConcurrent::run([=]{
        Read r{index,{},0,{}};
        try{
            while(r.page<s->pages()){
                require(unchanged(identity),"归档已移动或变化");
                r.rows=s->readPage(r.page);
                require(unchanged(identity),"归档已移动或变化");
                if(ms<0)return r;
                auto it=std::lower_bound(r.rows.cbegin(),r.rows.cend(),ms*hz/1000.,
                    [](const Packet &p,double tick){return p.tick<tick;});
                if(it!=r.rows.cend()){r.seq=it->seq;return r;}
                ++r.page;
            }
            r.error="时间超出归档范围";
        }catch(const Failure &e){r.error=e.text;}
        return r;
    }));
}
void EvidencePackets::reset(){
    ++generation; // Ignore outstanding archive timers and page reads.
    busy=false;target=last=0;page=0;
    archive.clear();source->clear();label->clear();label->setToolTip({});
    search->clear();position->clear();detail->clear();model.filter={};model.filter.hideSof=false;
    model.replace({});error.clear();
    if(indexed.isEmpty())session.reset();
}
void EvidencePackets::open(QJsonObject info,u64 seq,u64 end){
    reset();
    const int serial=generation;
    target=seq;last=end;
    archive=info["archive_id"].toString();
    source->setText("原始证据    "+info["path"].toString());
    QFileInfo file(info["local_path"].toString());
    if(!unchanged(info)){
        indexed={};session.reset();
        fail("归档已移动或变化");return;
    }
    label->setToolTip(file.absoluteFilePath());
    if(session && info==indexed){showPage(session->pageFor(target));return;}
    indexed={};
    busy=true;label->setText("正在验证归档…");
    Job job{file.absoluteFilePath()};
    job.digest=info.contains("sha256");
    session=std::shared_ptr<Session>(new Session(job),[](Session *s){
        s->stop=true;
        QtConcurrent::run([s]{delete s;});
    });
    auto timer=new QTimer(this);
    connect(timer,&QTimer::timeout,this,[=]{
        if(serial!=generation){timer->deleteLater();return;}
        Update u;
        if(!session->take(u))return;
        if(!u.finished){label->setText(QString("读取 %1%").arg(u.percent));return;}
        timer->deleteLater();
        if(!u.error.isEmpty()){fail(u.error);session.reset();return;}
        if(!unchanged(info) || (job.digest && info.value("sha256")!=u.sha256)){
            fail("归档已移动或变化");session.reset();return;
        }
        indexed=info;
        model.hz=u.stats.hz;
        showPage(session->pageFor(target));
    });
    timer->start(45);
}
QJsonObject EvidencePackets::state()const{
    int i=table->currentIndex().row();
    return {{"aiArchive",archive},{"aiLast",QString::number(last)},{"aiLoading",busy},{"aiError",error},
        {"aiSeq",i>=0 && i<model.rowCount()?QString::number(model.row(i).seq):QString()}};
}
}
