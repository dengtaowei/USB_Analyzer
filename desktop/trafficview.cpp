#include "trafficview.h"
#include <algorithm>
#include <QtConcurrent/QtConcurrentRun>
#include "session.h"
using namespace uba;
namespace {
void branch(QTreeWidgetItem *item,const DescriptorNode &node,int depth){
    item->setText(0,node.label);item->setText(1,node.value);item->setToolTip(1,node.value);
    item->setText(2,QString::number(node.seq));item->setData(0,Qt::UserRole,qulonglong(node.seq));
    for(auto &child:node.children)branch(new QTreeWidgetItem(item),child,depth+1);
    item->setExpanded(!depth || node.label.startsWith("配置 ") ||
                      node.label.startsWith("接口 ") || node.label=="BOS");
}
}

TrafficView::TrafficView(){
    auto body=new QVBoxLayout(this);
    body->setContentsMargins(0,4,0,0);
    auto bar=new QHBoxLayout;
    view->addItems({"传输  Transfer","事务  Transaction","设备描述符","全局查询"});
    category->addItem("全部",int(Category::All));
    category->addItem("端点",int(Category::Endpoints));
    category->addItem("控制",int(Category::Controls));
    category->addItem("SCSI",int(Category::Scsi));
    category->addItem("数据",int(Category::Data));
    category->addItem("异常与重试",int(Category::Problems));
    search->setPlaceholderText("筛选摘要、端点或包号，例如 WRITE、写保护、EP1 IN");
    search->setClearButtonEnabled(true);search->setMaxLength(512);
    omitNak->setToolTip("仅隐藏匹配到 NAK 应答的事务，保留原始包和统计。");
    bar->addWidget(view);bar->addWidget(category);bar->addWidget(omitNak);bar->addWidget(fold);
    fold->setToolTip("连续同地址、方向、端点的 NAK 合成一行，双击展开。");
    saved->setText("示例 / 历史");saved->setMenu(new QMenu(saved));
    saved->setPopupMode(QToolButton::InstantPopup);star->setMaximumWidth(38);
    star->setToolTip("在本机收藏或取消收藏该表达式");
    complete->setParent(this);
    complete->setModel(new QStringListModel(queryExamples(),complete));
    complete->setCaseSensitivity(Qt::CaseInsensitive);complete->setFilterMode(Qt::MatchContains);
    bar->addWidget(search,1);bar->addWidget(saved);bar->addWidget(star);
    connect(star,&QPushButton::clicked,this,[this]{
        auto text=search->text().trimmed();if(text.isEmpty())return;
        QSettings prefs("USB Scope","Protocols");
        auto list=prefs.value("favorites").toStringList();
        if(!list.removeAll(text))list.prepend(text);
        prefs.setValue("favorites",list);updateMenu();
    });
    bar->addWidget(focus);bar->addWidget(all);bar->addWidget(related);
    bar->addWidget(jump);bar->addWidget(end);
    body->addLayout(bar);body->addWidget(counts);body->addWidget(quality);
    quality->setObjectName("hint");quality->setWordWrap(true);
    auto split=new QSplitter(Qt::Vertical);
    body->addWidget(split,1);
    auto layout=new QVBoxLayout(chart);layout->setContentsMargins(0,0,0,0);
    auto toolbar=new QHBoxLayout;
    auto help=new QLabel("滚轮缩放 · 拖动平移 · Shift 拖动测量 · 单击查事务 · Ctrl 单击查包");
    help->setObjectName("hint");cursor->setObjectName("hint");cursor->setMinimumWidth(0);
    cursor->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    toolbar->addWidget(fit);toolbar->addWidget(zoom);toolbar->addWidget(help);toolbar->addWidget(cursor,1);
    layout->addLayout(toolbar);layout->addWidget(plot,1);split->addWidget(chart);
    split->addWidget(grid);split->addWidget(panel);
    split->setChildrenCollapsible(false);split->setSizes({260,240,290});
    panel->locate=[this](u64 seq){if(locate)locate(seq);};
    panel->select=[this](u64 seq){
        try{selectControl(seq);}catch(const Failure &e){total->setText(e.text);}
    };
    timing->setCheckable(true);
    connect(timing,&QPushButton::toggled,this,[this]{syncChart();});
    connect(zoom,&QPushButton::clicked,plot,&TimePlot::focus);
    connect(fit,&QPushButton::clicked,plot,&TimePlot::fit);
    plot->activate=[this](u64 seq,bool raw){if(!ready)return;if(raw && locate)locate(seq);else fromPacket(seq);};
    plot->message=[this](QString s){cursor->setText(s);cursor->setToolTip(s);};
    grid->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(grid,&QWidget::customContextMenuRequested,this,&TrafficView::context);
    grid->setColumnCount(9);
    grid->setHorizontalHeaderLabels({"类别","设备","端点","首包","末包","数据 B","耗时","NAK","摘要"});
    grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
    grid->setSelectionBehavior(QAbstractItemView::SelectRows);
    grid->setSelectionMode(QAbstractItemView::SingleSelection);
    grid->setAlternatingRowColors(true);grid->setShowGrid(false);
    grid->verticalHeader()->hide();grid->verticalHeader()->setDefaultSectionSize(29);
    grid->horizontalHeader()->setStretchLastSection(true);
    int widths[]={101,53,76,81,81,76,110,68,410};
    for(int i=0;i<9;++i)grid->setColumnWidth(i,widths[i]);
    grid->setToolTip("双击首包或末包定位原始包，双击其他列查看关联传输或事务。事务间隔为首包与末包起点之差。");
    auto legend=new QLabel("<b style='color:#ac630d'>NAK</b>  ·  <b style='color:#bf3c45'>STALL / 异常</b>");
    toolbar->insertWidget(2,legend);
    tree->setHeaderLabels({"设备与字段","值 / 描述","来源包"});
    tree->setColumnWidth(0,330);tree->setColumnWidth(2,115);
    tree->header()->setStretchLastSection(false);tree->header()->setSectionResizeMode(1,QHeaderView::Stretch);
    tree->setAlternatingRowColors(true);tree->setUniformRowHeights(true);
    tree->setToolTip("展开字段查看数值，双击跳到来源包。仅展示实际捕获的描述符。");
    body->addWidget(tree,1);
    auto pager=new QHBoxLayout;
    page->setRange(1,1);page->setKeyboardTracking(false);page->setPrefix("第 ");page->setSuffix(" 页");
    pager->addWidget(timing);pager->addWidget(total);pager->addStretch();pager->addWidget(prev);pager->addWidget(page);pager->addWidget(next);
    body->addLayout(pager);
    connect(prev,&QPushButton::clicked,this,[this]{page->stepDown();});
    connect(next,&QPushButton::clicked,this,[this]{page->stepUp();});
    connect(page,qOverload<int>(&QSpinBox::valueChanged),this,[this]{render();});
    auto reset=[this]{turn(1);restart();};
    connect(view,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,reset]{
        parentRow.reset();origin.reset();QSignalBlocker blocker(search);search->clear();reset();
        if(mode()==2 && report && !report->devices.isEmpty())
            page->setValue(int(report->history.size()+1));
    });
    connect(omitNak,&QCheckBox::toggled,this,[this,reset](bool on){
        QSignalBlocker b(fold);if(on)fold->setChecked(false);reset();
    });
    connect(fold,&QCheckBox::toggled,this,[this,reset](bool on){
        QSignalBlocker b(omitNak);if(on)omitNak->setChecked(false);reset();
    });
    debounce.setInterval(300);debounce.setSingleShot(true);
    connect(&debounce,&QTimer::timeout,this,&TrafficView::beginQuery);
    connect(search,&QLineEdit::returnPressed,this,[this]{
        if(debounce.isActive()){debounce.stop();beginQuery();}
    });
    connect(category,qOverload<int>(&QComboBox::currentIndexChanged),this,reset);
    connect(search,&QLineEdit::textChanged,this,reset);
    connect(all,&QPushButton::clicked,this,[this,reset]{
        if(origin && parentRow && parentRow->kind==EventKind::NakRun){
            const auto back=*origin;origin.reset();
            QSignalBlocker v(view),s(search),n(omitNak),f(fold);
            parentRow=back.parent;view->setCurrentIndex(back.mode);search->setText(back.text);
            omitNak->setChecked(false);fold->setChecked(true);
            reset();
            returnRow=qint64(back.page-1)*PageSize+back.row;
        }else{parentRow.reset();origin.reset();reset();}
    });
    connect(related,&QPushButton::clicked,this,[this]{follow();});
    connect(grid,&QTableWidget::itemSelectionChanged,this,[this]{buttons();});
    connect(tree,&QTreeWidget::itemSelectionChanged,this,[this]{buttons();});
    connect(grid,&QTableWidget::cellDoubleClicked,this,[this](int,int col){
        if(col==4)end->click();else if(col==3 || !related->isEnabled())jump->click();else follow();
    });
    connect(tree,&QTreeWidget::itemDoubleClicked,this,[this]{jump->click();});
    connect(jump,&QPushButton::clicked,this,[this]{if(locate && selected())locate(selected());});
    connect(end,&QPushButton::clicked,this,[this]{if(locate && selected(true))locate(selected(true));});
    display({},false);
}
u64 TrafficView::selected(bool last) const{
    if(mode()==2)return tree->currentItem()?tree->currentItem()->data(0,Qt::UserRole).toULongLong():0;
    int i=grid->currentRow();
    if(i<0 || i>=shown.size())return 0;
    return last?shown[i].last:shown[i].first;
}
void TrafficView::buttons(){
    bool selectedRow=selected()!=0;
    jump->setEnabled(ready && selectedRow);end->setEnabled(ready && selectedRow);
    auto row=shown.value(grid->currentRow());
    bool run=row.kind==EventKind::NakRun,packet=row.kind==EventKind::Packet;
    related->setText(run?"展开 NAK":packet?"查看事务":relatedMode()?"关联事务":"所属传输");
    related->setEnabled(ready && mode()!=2 && selectedRow && (row.owner || run || packet));
    zoom->setEnabled(selectedRow && row.timed());
    plot->highlight(row);
    if(ready && mode()!=2 && row.kind==EventKind::Control)
        panel->display(report,row.first,archive?archive->job.path:QString());
    else panel->display({},0,{});
    prev->setEnabled(page->value()>1);next->setEnabled(page->value()<page->maximum());
}
void TrafficView::display(TrafficSnapshot snapshot,bool complete,iso::Snapshot streams,
                          std::shared_ptr<const Session> session){
    media=std::move(streams);archive=std::move(session);
    // Let one live search finish even when the producer publishes faster.
    // The final snapshot and session resets always take precedence.
    if((cancelled || debounce.isActive()) && !complete && snapshot && report)return;
    ready=complete;
    if(snapshot==report && report && !complete){buttons();return;}
    if(snapshot!=report){pages.reset();results.reset();}
    report=std::move(snapshot);
    if(!report){
        cursor->clear();
        counts->setText("等待协议分析数据");quality->clear();
        parentRow.reset();origin.reset();turn(1);
        QSignalBlocker s(search),c(category);
        search->clear();category->setCurrentIndex(0);
    }else{
        const auto &r=*report;
        counts->setText(QString("事务 %1    控制成功 %2（未成功 %10）    已确认数据 %3    等时数据 %4    NAK %5    NYET %6    STALL %7    SCSI %8（失败 %9）")
            .arg(r.transactions.size()).arg(r.controls).arg(r.accepted).arg(r.iso).arg(r.naks).arg(r.nyets).arg(r.stalls).arg(r.commands).arg(r.failedCommands).arg(r.failedControls));
        if(r.summarizedNak)counts->setText(counts->text()+QString("    另汇总 NAK %1 对").arg(r.summarizedNak));
        quality->setText(QString("接收异常 %1    采集缺口 %2    截短 %3    未确认 %4    无法归类 %5    推断关联 %6    可能重试 %7    Toggle 疑点 %8")
            .arg(r.errors).arg(r.gaps).arg(r.truncated).arg(r.unresolved).arg(r.unknown).arg(r.inferred).arg(r.retries).arg(r.duplicates));
    }
    if(isVisible() || !report)restart();
}
BrowseOptions TrafficView::browseOptions()const{
    BrowseOptions opt;
    opt.transactions=mode()==1;
    opt.text=search->text().trimmed();
    if(opt.transactions){
        opt.hideNak=omitNak->isChecked();
        if(parentRow)opt.bounds={parentRow->first,parentRow->last,parentRow->owner};
    }else opt.category=Category(category->currentData().toInt());
    return opt;
}
void TrafficView::turn(int n){
    QSignalBlocker block(page);page->setValue(n);
}
void TrafficView::restart(){
    stopQuery();results.reset();pages.reset();
    returnRow=-1;
    syncChart();
    grid->parentWidget()->setVisible(mode()!=2);
    auto global=mode()==3;
    search->setStyleSheet({});
    search->setPlaceholderText(global?"全归档  ·  transfer.duration > 10ms  或  pid == NAK":"筛选摘要、端点或包号，例如 WRITE、写保护、EP1 IN");
    if(search->completer()!=(global?complete:nullptr))search->setCompleter(global?complete:nullptr);
    saved->setVisible(global);star->setVisible(global);
    if(global)updateMenu();
    fold->setVisible(mode()==1 || (global && search->text().contains("transaction.",Qt::CaseInsensitive)));
    timing->setVisible(mode()!=2);
    category->setVisible(mode()==0);grid->setVisible(mode()!=2);tree->setVisible(mode()==2);
    omitNak->setVisible(mode()==1);
    end->setVisible(mode()!=2);search->setVisible(mode()!=2);related->setVisible(mode()!=2);
    related->setText(mode()?"所属传输":"关联事务");
    all->setVisible(parentRow.has_value());focus->setVisible(mode()==2 || parentRow.has_value());
    all->setText(parentRow && parentRow->kind==EventKind::NakRun && origin?"收起 NAK":"解除关联");
    focus->setText(parentRow?QString(parentRow->kind==EventKind::NakRun?"NAK #%1":"传输 #%1").arg(parentRow->first):"按设备分页 · 双击字段定位原始包");
    jump->setText(mode()==2?"定位来源":"定位首包");
    if(!report || mode()==2){render();return;}
    const auto options=browseOptions();
    const bool folded=mode()==1 && fold->isChecked();
    if(!global && !folded && !options.filtered()){
        pages=std::make_shared<ProtocolPages>(report,options);
        render();return;
    }
    shown.clear();grid->setRowCount(0);page->setEnabled(false);buttons();
    prev->setEnabled(false);next->setEnabled(false);
    if(!ready && (global || folded)){total->setText("待采集或回放完成后可查询");return;}
    if(global && options.text.isEmpty()){total->setText("输入表达式或选择查询示例");return;}
    total->setText("正在查询全量索引…");
    if(!options.text.isEmpty())debounce.start();else beginQuery();
}
void TrafficView::describe(u64 index){
    tree->clear();
    auto n=report?report->history.size():0;
    if(!report || index>=n+report->devices.size()){
        tree->addTopLevelItem(new QTreeWidgetItem({"未捕获设备描述符","请从插入设备前开始采集"}));
        return;
    }
    auto d=index<n?report->history.at(index):report->devices.at(int(index-n));
    auto item=new QTreeWidgetItem(tree);
    branch(item,d.tree(),0);tree->setCurrentItem(item);
}
void TrafficView::failure(const QString &error){
    grid->setUpdatesEnabled(true);grid->setRowCount(0);tree->clear();
    shown.clear();total->setText(error);buttons();
}
void TrafficView::render(int target){
    try{
        const u64 n=results?results->size():mode()==2 && report?report->history.size()+report->devices.size():
            pages?pages->size():0;
        const int size=pageSize();
        QSignalBlocker blocker(page);
        page->setMaximum(qMax(1,int((n+size-1)/size)));page->setEnabled(n>u64(size));
        auto start=u64(page->value()-1)*size;
        const u64 stop=qMin(n,start+size);
        total->setText(QString("%1 – %2 / %3 %4   ·   共 %5 页").arg(n?start+1:0).arg(stop).arg(n)
                       .arg(mode()==2?"次枚举":mode()==1 && !fold->isChecked()?"笔事务":"条记录").arg(page->maximum()));
        shown.clear();
        if(mode()==2){describe(start);buttons();return;}
        tree->clear();
        if(results && n)shown=results->block(page->value()-1);
        else if(pages)shown=pages->page(start,size);
        grid->setUpdatesEnabled(false);
        grid->setRowCount(shown.size());
        for(int i=0;i<shown.size();++i){
            const auto &row=shown.at(i);
            auto labels=displayFields(row);
            labels.insert(6,row.timed() && (row.last!=row.first || row.kind==EventKind::Poll)?durationText(row.span,report->hz):"—");
            labels.insert(7,row.naks?QString::number(row.naks):"—");
            for(int j=0;j<labels.size();++j){
                auto item=grid->item(i,j);
                if(!item){item=new QTableWidgetItem;grid->setItem(i,j,item);}
                item->setText(labels.at(j));
                item->setToolTip(j==6?"首末包起点间隔 · "+labels.at(j):labels.at(j));
            }
        }
        if(!shown.isEmpty()){
            int i=qBound(0,target,shown.size()-1);
            grid->selectRow(i);
            grid->scrollToItem(grid->item(i,0),QAbstractItemView::PositionAtCenter);
        }
        grid->setUpdatesEnabled(true);buttons();
    }catch(const Failure &e){failure(e.text);}
}
void TrafficView::navigate(int tab,u64 index){
    if(!parentRow || parentRow->kind!=EventKind::NakRun)origin.reset();
    QSignalBlocker v(view),s(search),c(category),n(omitNak),f(fold);
    view->setCurrentIndex(tab);search->clear();category->setCurrentIndex(0);
    if(tab==1 && (!parentRow || parentRow->kind==EventKind::NakRun)){omitNak->setChecked(false);fold->setChecked(false);}
    turn(1);restart();
    if(!parentRow){
        turn(int(index/PageSize)+1);render(int(index%PageSize));
    }
}
void TrafficView::selectControl(u64 seq){
    require(ready && report,"请先打开归档并等待分析完成");
    const auto row=control::lookup(*report,seq);
    require(bool(row),"请输入 EP0 SETUP 或关联 DATA0 的包号");
    const auto index=report->transferAt(row->first);
    require(index>=0,"未找到控制传输");
    parentRow.reset();navigate(0,report->endpoints.size()+u64(index));
    panel->expand();
}
void TrafficView::fromPacket(u64 seq){
    if(!report || !ready)return;
    try{
        auto found=report->transactionAt(seq);
        if(found<0){total->setText(QString("包 #%1 未关联到可识别事务").arg(seq));return;}
        parentRow.reset();navigate(1,u64(found));
    }catch(const Failure &e){failure(e.text);}
}
void TrafficView::follow(){
    if(!report || !ready || grid->currentRow()<0 || grid->currentRow()>=shown.size())return;
    const auto row=shown.at(grid->currentRow());
    if(row.kind==EventKind::Packet){fromPacket(row.first);return;}
    if(row.kind==EventKind::NakRun){
        if(!origin)origin=Origin{mode(),page->value(),grid->currentRow(),search->text(),parentRow};
        parentRow=row;navigate(1,0);return;
    }
    if(!row.owner)return;
    try{
        if(relatedMode()==1){parentRow=row;navigate(1,0);return;}
        auto found=report->transferAt(row.owner);
        if(found<0){total->setText("当前事务未关联到传输");return;}
        parentRow.reset();navigate(0,report->endpoints.size()+u64(found));
    }catch(const Failure &e){failure(e.text);}
}
int TrafficView::relatedMode()const{
    const auto row=shown.value(grid->currentRow());
    return row.kind==EventKind::Transaction?0:1;
}
void TrafficView::syncChart(){
    timing->setEnabled(ready && report && report->hz && mode()!=2);
    bool on=timing->isChecked() && timing->isEnabled();
    chart->setVisible(on);
    plot->bind(on?report:TrafficSnapshot{},on?media:iso::Snapshot{});
}
void TrafficView::stopQuery(){
    debounce.stop();
    if(cancelled)cancelled->store(true);
    cancelled.reset();
}
void TrafficView::beginQuery(){
    if(!report)return;
    auto cancel=cancelled=std::make_shared<std::atomic_bool>(false);
    struct Output {
        std::shared_ptr<Results> rows;
        std::shared_ptr<const ProtocolPages> pages;
        QString error;
    };
    auto task=new QFutureWatcher<Output>(this);
    const auto text=search->text().trimmed();
    const bool typed=mode()==3;
    const auto browse=browseOptions();
    QueryOptions opt{typed?text:QString(),fold->isChecked() && (mode()==1 || (typed && text.contains("transaction.",Qt::CaseInsensitive)))};
    if(!typed){
        opt.first=1;
        if(parentRow){opt.owner=parentRow->owner;opt.first=parentRow->first;opt.last=parentRow->last;}
    }
    connect(task,&QFutureWatcher<Output>::finished,this,[this,task,cancel,text,typed]{
        task->deleteLater();
        if(cancel->load())return;
        cancelled.reset();
        auto answer=task->result();
        if(!answer.error.isEmpty()){
            search->setStyleSheet("border:1px solid #be4446;");
            failure(answer.error);return;
        }
        results=answer.rows;pages=answer.pages;
        if(typed){
            recent.removeAll(text);recent.prepend(text);while(recent.size()>12)recent.removeLast();
            updateMenu();
        }
        render();
        if(returnRow>=0){
            turn(returnRow/PageSize+1);render(returnRow%PageSize);returnRow=-1;
        }
    });
    auto snapshot=report;auto streams=media;auto file=archive;
    task->setFuture(QtConcurrent::run([snapshot,streams,file,opt,cancel,text,typed,browse]{
        Output answer;
        try{
            if(!typed && !opt.fold){
                answer.pages=std::make_shared<ProtocolPages>(snapshot,browse,[&]{return cancel->load();});
                return answer;
            }
            answer.rows=std::make_shared<Results>();
            query(*snapshot,streams.get(),file.get(),opt,[&](const Observation &row){
                if(typed || text.isEmpty() || displayFields(row).join(' ').contains(text,Qt::CaseInsensitive))
                    answer.rows->append(row);
            },[&]{return cancel->load();});
        }catch(const Failure &e){answer.error=e.text;}
        catch(const std::exception &e){answer.error=QString::fromLocal8Bit(e.what());}
        return answer;
    }));
}
void TrafficView::applyQuery(const QString &expression){
    view->setCurrentIndex(3);
    search->setText(expression);
}
void TrafficView::updateMenu(){
    QSettings prefs("USB Scope","Protocols");
    auto favorites=prefs.value("favorites").toStringList();
    star->setText(favorites.contains(search->text().trimmed())?"★":"☆");
    auto menu=saved->menu();menu->clear();
    auto add=[&](const QString &title,const QStringList &items){
        if(items.isEmpty())return;
        menu->addSection(title);
        for(const auto &q:items)
            menu->addAction(q.left(85).replace("&","&&"),this,[this,q]{applyQuery(q);});
    };
    add("收藏",favorites);add("最近查询",recent.mid(0,6));add("示例",queryExamples());
}
void TrafficView::context(QPoint pos){
    int i=grid->rowAt(pos.y());
    if(i<0 || i>=shown.size())return;
    grid->selectRow(i);
    auto row=shown.at(i);
    QMenu menu;
    auto offer=[&](QString q){
        menu.addAction(QString(q).replace("&","&&"),this,[this,q]{applyQuery(q);});
    };
    if(row.kind==EventKind::Control && ready)
        menu.addAction("按 SETUP 字段触发…",panel->setup,&QPushButton::click);
    menu.addSection("全局查询");
    if(row.address>=0)offer("addr == "+QString::number(row.address));
    if(row.address>=0 && row.endpoint>=0)offer(QString("addr == %1 && ep == %2").arg(row.address).arg(row.endpoint&15)+
                       ((row.endpoint&15)?(row.endpoint&128?" && direction == IN":" && direction == OUT"):""));
    if(row.kind==EventKind::Control){
        offer("control.request == "+row.code);
        offer("control.status == "+row.result);
    }
    if(row.kind==EventKind::Scsi){offer("scsi.opcode == "+row.code);offer("scsi.status == "+row.result);}
    if(row.kind==EventKind::Poll)offer(QString("poll.count >= 1 && addr == %1 && ep == %2").arg(row.address).arg(row.endpoint&15));
    else if(row.naks)offer("transaction.reply == NAK");
    if(row.timed() && row.owner)offer("transfer.duration > 10ms");
    if(row.kind==EventKind::Video)offer("uvc.frame.error == true");
    if(row.kind==EventKind::Audio)offer("uac.sample_rate == 48000");
    if(!menu.isEmpty())menu.exec(grid->viewport()->mapToGlobal(pos));
}
