#include "scope.h"
#include "instrumentlock.h"
#include "workspace/view.h"
#include "policy/policyeditor.h"
#include "control/evidence.h"
#include "theme/theme.h"
#include "busview.h"
#include "hardware.h"
#include "scopeagent.h"
#include "packetview.h"
#include "iso/view.h"
#include "iso/profileeditor.h"
#include "session.h"
#include "services.h"
#include "trafficview.h"
#include "filter.h"
#include <QtWidgets>
#include <algorithm>
#include <cmath>

namespace {
using namespace uba;
using namespace scopeui;
QIcon pulseIcon(){
    QPixmap px(96,96);px.fill(Qt::transparent);
    QPainter p(&px);p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QColor("#23d4bb"));p.setPen(Qt::NoPen);p.drawRoundedRect(0,0,96,96,23,23);
    p.setPen(QPen(QColor("#10273b"),8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    QPolygon path;path<<QPoint(16,62)<<QPoint(32,62)<<QPoint(32,31)<<QPoint(58,31)
                     <<QPoint(58,62)<<QPoint(79,62);
    p.drawPolyline(path);return QIcon(px);
}
QLabel *text(QString s,QString name={}){
    auto *l=new QLabel(s);l->setObjectName(name);return l;
}
QPushButton *button(QString s,QString name={}){
    auto *b=new QPushButton(s);b->setObjectName(name);b->setCursor(Qt::PointingHandCursor);
    return b;
}
QHBoxLayout *bar(QVBoxLayout *column,QString name,int x,int y){
    auto *frame=new QFrame;
    frame->setObjectName(name);
    auto *line=new QHBoxLayout(frame);line->setContentsMargins(x,y,x,y);line->setSpacing(10);
    column->addWidget(frame);
    return line;
}
class Scope final:public QMainWindow {
    const Services services;
    Workspace *investigation=new Workspace;
    QPushButton *switchMode=button("AI 工作台","agent");
    PacketTable model;
    QTableView *table=new QTableView;
    Timeline *graph=new Timeline(&model);
    QPushButton *busToggle=button("总线事件");
    BusView *busView=new BusView;
    QPushButton *isoToggle=button("等时分析");
    StreamView *streams=new StreamView;
    std::shared_ptr<iso::Analyzer> streamAnalyzer;
    iso::Snapshot streamData;
    std::shared_ptr<Traffic> traffic;
    TrafficView *trafficView=new TrafficView;
    QPushButton *trafficToggle=button("协议分析");
    QPushButton *transaction=button("查看事务");
    QComboBox *speed=new QComboBox,*mode=new QComboBox,*pid=new QComboBox,*addr=new QComboBox,*ep=new QComboBox;
    QSpinBox *duration=new QSpinBox;
    QLineEdit *expr=new QLineEdit;
    QString hardware;
    PolicyEditor *policyEditor=new PolicyEditor;
    QWidget *workspace=new QWidget,*bankRow=new QWidget;
    QPushButton *policyButton=button("采集策略"),*backToPolicy=button("返回采集策略");
    QLabel *policySummary=text("","title");
    QPushButton *jumpTrigger=new QPushButton,*statView=button("端点统计");
    QJsonObject setupPreview;
    void clearPreview(){setupPreview={};}
    bool drafting=false;
    bool editing()const{return drafting;}
    void editSetup(u64 packet);
    policy::Draft currentDraft()const;
    control::Record setupRecord(u64 packet)const;
    void beginPolicy(const policy::Draft &,std::optional<control::Record> packet={});
    void closePolicy();
    struct PacketBookmark {
        Filter applied;
        QString expression;
        int pid,address,endpoint,page,row,scrollX,scrollY;
        bool hideSof,hideNak,errors,follow;
        QPushButton *view;
    };
    std::optional<PacketBookmark> bookmark;
    void previewPolicyPacket(u64 seq);
    void returnToPolicy();
    void applyPolicy(const QString &);
    void describePolicy();
    QTableWidget *statTable=new QTableWidget;
    void showSnapshots();
    QCheckBox *hide=new QCheckBox("隐藏 SOF"),*onlyBad=new QCheckBox("仅异常"),*follow=new QCheckBox("跟随");
    QCheckBox *hideNak=new QCheckBox("隐藏 NAK 事务");
    QPushButton *go=button("▶  开始采集","go"),*stop=button("■  停止","stop"),*open=button("打开归档"),
        *save=button("导出 PCAPNG"),*folder=button("保存位置"),*prev=button("‹"),*next=button("›"),
        *copy=button("复制 HEX","link"),*agentToggle=button("AI 联调","agent"),*reset=button("重置"),
        *report=button("联调报告","agent");
    ScopeAgent *agent=nullptr;
    QLabel *actionText=text("","action");
    void bindAgent();
    QJsonObject sessionStatus() const;
    QLabel *device=text("","connected"),*state=text("就绪","tag"),*page=text("","hint"),
        *info=text("","hint"),*path=text("","hint"),*total=text("0","number"),*kept=text("0","number"),
        *folded=text("0","number"),*lost=text("0","number"),*err=text("0","number"),
        *detailTitle=text("包详情","title"),*matches=text("0 包","tag"),*clock=text("","hint");
    QTextBrowser *details=new QTextBrowser,*dump=new QTextBrowser;
    QProgressBar *progress=new QProgressBar;
    QTimer filterTimer;
    QElapsedTimer elapsed;
    std::shared_ptr<Session> session;
    std::unique_ptr<StreamReplay> replay;
    Session *activeSession() const{return replay?replay->session.get():session.get();}
    QString dir,current,lastInfo,streamProfile,replayError;
    QJsonArray streamConfig;
    QString replayStreams(const QVector<iso::Format> &formats,const QString &source);
    Stats stats;
    int currentPage=0,pageCount=0;
    bool busy=false,closing=false,success=false,invalid=false;
    void layoutUi();
    void bind();
    void refreshDevice();
    void setState();
    void showDetails();
    void showStats();
    void refilter();
    void updateTable(bool reset=false);
    void select(int row);
    void changePage(int offset);
    void reveal(u64 seq);
    void tick();
    void savePcap();
    void start();
    void launch(const Job &job);
    void message(QString s,bool error=false);
    void help();
public:
    explicit Scope(Services config):services(std::move(config)){
        setWindowTitle("USB Scope   ·   USB 2.0 协议分析仪");
        setWindowIcon(pulseIcon());setMinimumSize(1150,710);resize(1470,885);
        auto area=QGuiApplication::primaryScreen()->availableGeometry();
        resize(qMin(width(),area.width()-24),qMin(height(),area.height()-44));
        dir=QSettings().value("captureDir",QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)+"/USB Scope").toString();
        layoutUi();bind();bindAgent();refreshDevice();setState();refilter();
        message("已就绪，连接分析仪后开始采集，或打开 .uba 文件");
        setAcceptDrops(true);
    }
    void load(const QString &name){if(!busy && !editing()) launch({QFileInfo(name).absoluteFilePath()});}
    void enableAgent(){agentToggle->setChecked(true);}
    void preview(const QString &name){
        auto t=new QTimer(this);
        connect(t,&QTimer::timeout,this,[=]{
            if(busy) return;
            t->stop();
            if(!success){qApp->exit(1);return;}
            QTimer::singleShot(240,this,[=]{qApp->exit(grab().save(name)?0:1);});
        });t->start(100);
    }
protected:
    void closeEvent(QCloseEvent *e) override{
        agentToggle->setChecked(false);
        if(busy){
            closing=true;activeSession()->stop=true;e->ignore();message("等待板端收尾并保存归档…");return;
        }
        e->accept();
    }
    void dragEnterEvent(QDragEnterEvent *e) override{
        if(!busy && !editing() && e->mimeData()->hasUrls() && e->mimeData()->urls().first().toLocalFile().endsWith(".uba",Qt::CaseInsensitive)) e->acceptProposedAction();
    }
    void dropEvent(QDropEvent *e) override{load(e->mimeData()->urls().first().toLocalFile());}
};


void Scope::layoutUi(){
    auto root=new QWidget;root->setObjectName("root");setCentralWidget(root);
    auto column=new QVBoxLayout(root);column->setContentsMargins(0,0,0,0);column->setSpacing(0);
    auto head=bar(column,"head",18,10);
    auto mark=text("");mark->setPixmap(windowIcon().pixmap(31,31));head->addWidget(mark);
    head->addWidget(text("USB Scope","brand"));head->addSpacing(8);
    switchMode->setCheckable(true);head->addWidget(switchMode);
    actionText->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    head->addWidget(actionText,1);
    head->addWidget(device);head->addSpacing(6);head->addWidget(text("PL  /  USB3300    ·    PS  /  USB0","sub"));
    head->addSpacing(8);head->addWidget(report);head->addWidget(agentToggle);
    auto modes=new QStackedWidget;
    auto manual=new QWidget;
    column->addWidget(modes,1);
    modes->addWidget(manual);modes->addWidget(investigation);
    connect(switchMode,&QPushButton::toggled,this,[=](bool ai){
        modes->setCurrentIndex(ai?1:0);
        switchMode->setText(ai?"返回 Manual":"AI 工作台");
        setAcceptDrops(!ai);
    });
    auto body=new QVBoxLayout(manual);body->setContentsMargins(12,11,12,8);body->setSpacing(9);
    auto tools=bar(body,"toolbar",12,9);
    tools->setSpacing(Theme::toolbarSpacing());
    mode->addItems({"RAW","FILTER"});
    mode->setToolTip("RAW 全量采集。FILTER 可汇总空闲、压缩轮询，并按顺序执行最多四条保留、截短或触发规则。");
    duration->setRange(1,CapturePolicy().maxMs()/1000);duration->setValue(60);duration->setSuffix(" 秒");duration->setMinimumWidth(90);
    tools->addWidget(go);tools->addWidget(stop);tools->addSpacing(10);
    speed->addItem("HS","hs");speed->addItem("FS","fs");
    speed->setToolTip("J4 被测总线速率，HS 480 Mb/s，FS 12 Mb/s。开始采集时应用。根据被测设备实际速率手动选择。");
    tools->addWidget(text("监听","hint"));tools->addWidget(speed);
    tools->addWidget(text("模式","hint"));tools->addWidget(mode);
    tools->addWidget(text("时长上限","hint"));tools->addWidget(duration);
    tools->addWidget(clock);tools->addStretch();
    trafficToggle->setCheckable(true);trafficToggle->setShortcut(QKeySequence("Ctrl+T"));
    trafficToggle->setToolTip("传输、事务与设备描述符   Ctrl+T");tools->addWidget(trafficToggle);
    busToggle->setCheckable(true);
    busToggle->setToolTip("Reset、Suspend、Resume 与高速接收盲区   Ctrl+B");
    busToggle->setShortcut(QKeySequence("Ctrl+B"));tools->addWidget(busToggle);
    isoToggle->setCheckable(true);isoToggle->setToolTip("切换数据包与等时流分析   Ctrl+I");
    isoToggle->setShortcut(QKeySequence("Ctrl+I"));tools->addWidget(isoToggle);
    tools->addWidget(folder);tools->addWidget(open);tools->addWidget(save);
    auto bankBar=new QHBoxLayout(bankRow);bankBar->setContentsMargins(0,0,0,0);
    body->addWidget(bankRow);bankRow->hide();
    policySummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    policySummary->setWordWrap(true);
    bankBar->addWidget(policyButton);bankBar->addWidget(policySummary,1);
    connect(policyButton,&QPushButton::clicked,this,[this]{beginPolicy(currentDraft());});
    trafficView->panel->trigger=[this](u64 packet){editSetup(packet);};
    policyEditor->commit=[this](const QString &s){applyPolicy(s);};
    connect(policyEditor->cancel,&QPushButton::clicked,this,&Scope::closePolicy);
    policyEditor->setup->locate=[this](u64 seq){previewPolicyPacket(seq);};
    connect(backToPolicy,&QPushButton::clicked,this,&Scope::returnToPolicy);
    body->addWidget(backToPolicy);backToPolicy->hide();
    body->addWidget(policyEditor,1);policyEditor->hide();
    body->addWidget(workspace,1);
    auto work=new QVBoxLayout(workspace);work->setContentsMargins(0,0,0,0);work->setSpacing(9);
    connect(speed,qOverload<int>(&QComboBox::currentIndexChanged),this,&Scope::describePolicy);
    connect(mode,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index){
        // A first RAW shortcut starts with no implicit compression. Once selected,
        // the FILTER policy survives mode changes and is shared by all shortcuts.
        if(index==1 && hardware.isEmpty())hardware=policyEditor->presets->itemData(0).toString();
        clearPreview();describePolicy();setState();
    });
    statView->setCheckable(true);statView->hide();tools->addWidget(statView);
    jumpTrigger->hide();
    jumpTrigger->setToolTip("清除显示过滤，跳到首次触发关联的包");
    connect(jumpTrigger,&QPushButton::clicked,this,[this]{reveal(stats.triggerSeq);});
    tools->addWidget(jumpTrigger);
    open->setShortcut(QKeySequence::Open);save->setShortcut(QKeySequence("Ctrl+E"));
    auto met=bar(work,"metrics",18,10);
    auto metric=[=](QString label,QLabel *v){
        auto m=new QVBoxLayout;m->setSpacing(3);m->addWidget(text(label,"hint"));m->addWidget(v);
        met->addLayout(m);met->addSpacing(19);
    };
    metric("总包数",total);metric("归档包",kept);metric("硬件汇总",folded);metric("已知丢包",lost);metric("异常包",err);
    met->addSpacing(12);met->addWidget(text("页内分布","hint"));met->addWidget(graph,1);
    auto filters=bar(work,"filter",12,9);
    pid->addItem("全部 PID");for(int i=0;i<PidCount;i++)pid->addItem(pidName(i));
    addr->addItem("地址");for(int i=0;i<=127;i++)addr->addItem(QString::number(i));
    ep->addItem("端点");for(int i=0;i<=15;i++)ep->addItem(QString::number(i));
    expr->setObjectName("expr");expr->setClearButtonEnabled(true);
    expr->setPlaceholderText("输入条件，如  token=SETUP  data=80:06");
    expr->setMaxLength(512);hide->setChecked(true);follow->setChecked(true);
    auto tips=button("?","help");
    tips->setToolTip("Filter 语法与示例");
    connect(tips,&QPushButton::clicked,this,&Scope::help);
    connect(reset,&QPushButton::clicked,this,[=]{
        pid->setCurrentIndex(0);addr->setCurrentIndex(0);ep->setCurrentIndex(0);
        expr->clear();onlyBad->setChecked(false);hide->setChecked(true);hideNak->setChecked(false);refilter();
    });
    filters->addWidget(text("FILTER","tag"));filters->addWidget(expr,1);filters->addWidget(tips);
    filters->addWidget(pid);filters->addWidget(addr);filters->addWidget(ep);
    hideNak->setToolTip("隐藏 IN → NAK、PING → NAK、OUT → DATA → NAK。保留未配对的 NAK 和异常包。仅影响显示及按显示导出。");
    filters->addWidget(hide);filters->addWidget(hideNak);filters->addWidget(onlyBad);filters->addWidget(reset);
    auto split=new QSplitter;split->setHandleWidth(9);split->setChildrenCollapsible(false);
    auto left=new QWidget;auto list=new QVBoxLayout(left);list->setContentsMargins(0,0,0,0);list->setSpacing(0);
    auto strip=bar(list,"strip",10,3);
    strip->addWidget(text("数据包","title"));strip->addWidget(matches);strip->addStretch();
    strip->addWidget(transaction);strip->addWidget(follow);strip->addSpacing(8);strip->addWidget(prev);strip->addWidget(page);strip->addWidget(next);
    transaction->setToolTip("查找所选原始包所属事务   Ctrl+J");
    transaction->setShortcut(QKeySequence("Ctrl+J"));
    connect(transaction,&QPushButton::clicked,this,[this]{
        int i=table->currentIndex().row();
        if(busy || i<0 || i>=model.rowCount())return;
        const auto seq=model.row(i).seq;
        trafficToggle->setChecked(true);trafficView->fromPacket(seq);
    });
    prev->setFixedWidth(32);next->setFixedWidth(32);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table,&QWidget::customContextMenuRequested,this,[this](QPoint point){
        int row=table->indexAt(point).row();
        if(busy || editing() || row<0)return;
        const auto packet=model.row(row);
        QMenu menu(this);
        bool setup=packet.pid==Setup || (packet.data() && packet.token==Setup);
        if(!setup && !(packet.data() && !packet.bad() && !packet.inferred &&
                     (packet.token==In || packet.token==Out)))return;
        menu.addAction(setup?"按 SETUP 字段触发…":"从此 DATA 包生成硬件触发规则…");
        if(!menu.exec(table->viewport()->mapToGlobal(point)) || busy || editing())return;
        if(setup){editSetup(packet.seq);return;}
        try{auto d=currentDraft();d.addData(packet);beginPolicy(d);}
        catch(const Failure &e){message(e.text,true);}
    });
    table->setModel(&model);table->setShowGrid(false);table->setAlternatingRowColors(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(29);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->horizontalHeader()->setMinimumSectionSize(42);
    int widths[]={84,122,85,82,54,52,58,190,75};
    for(int i=0;i<9;i++)table->setColumnWidth(i,widths[i]);
    table->horizontalHeader()->setSectionResizeMode(7,QHeaderView::Stretch);
    table->setItemDelegateForColumn(3,new Badge(table));
    table->horizontalHeader()->setToolTip("时间从采集开始计，Δ 为相邻原始包起点间隔。字节数包含 PID 和 CRC。");
    list->addWidget(table,1);
    auto right=new QFrame;right->setObjectName("detail");right->setMinimumWidth(338);
    auto panel=new QVBoxLayout(right);panel->setContentsMargins(14,10,14,12);panel->setSpacing(5);
    auto line=new QHBoxLayout;line->addWidget(detailTitle);line->addStretch();line->addWidget(copy);panel->addLayout(line);
    details->setFrameStyle(0);details->document()->setDocumentMargin(1);
    auto inspector=new QSplitter(Qt::Vertical);
    inspector->setChildrenCollapsible(false);
    inspector->setHandleWidth(5);
    inspector->addWidget(details);
    auto hexPane=new QWidget;
    auto hexLayout=new QVBoxLayout(hexPane);
    hexLayout->setContentsMargins(0,0,0,0);
    hexLayout->addWidget(text("原始字节    /    HEX + ASCII","hint"));
    dump->setObjectName("hex");dump->setLineWrapMode(QTextEdit::NoWrap);dump->document()->setDocumentMargin(4);
    dump->setMinimumHeight(78);
    hexLayout->addWidget(dump);
    inspector->addWidget(hexPane);
    inspector->setSizes({360,140});
    panel->addWidget(inspector,1);
    split->addWidget(left);split->addWidget(right);split->setSizes({1020,365});
    split->setStretchFactor(0,1);split->setStretchFactor(1,0);
    work->addWidget(split,1);work->addWidget(streams,1);streams->hide();
    auto filterBar=filters->parentWidget();
    work->addWidget(statTable,1);statTable->hide();
    statTable->setColumnCount(16);
    statTable->setHorizontalHeaderLabels({"快照 ms","设备 / 端点","包数","载荷 B","DATA","NAK","STALL","RX 错误",
        "最短 ticks","最长 ticks","长度分布","间隔分布","周期微帧","疑似重试","Toggle 异常","估计缺期"});
    statTable->setEditTriggers(QAbstractItemView::NoEditTriggers);statTable->setAlternatingRowColors(true);
    statTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    statTable->setToolTip("最近 256 行。长度分箱上界为 0、8、64、192、512 B。间隔分箱上界为 7499、7500、7501、15000、60000 ticks。最后一箱包含更大的值。");
    work->addWidget(busView,1);busView->hide();
    work->addWidget(trafficView,1);trafficView->hide();
    trafficView->locate=[this](u64 seq){reveal(seq);};
    auto switchView=[=]{
        const bool protocol=trafficToggle->isChecked();
        met->parentWidget()->setVisible(!protocol);
        trafficView->setVisible(protocol);
        trafficToggle->setText(protocol?"返回数据包":"协议分析");
        const bool bus=busToggle->isChecked();
        busView->setVisible(bus);
        if(bus)busView->display(stats);
        bool iso=isoToggle->isChecked(),periodic=statView->isChecked();
        split->setVisible(!protocol && !iso && !periodic && !bus);filterBar->setVisible(!protocol && !iso && !periodic && !bus);
        streams->setVisible(iso);statTable->setVisible(periodic);
        isoToggle->setText(iso?"返回数据包":"等时分析");
        statView->setText(periodic?"返回数据包":"端点统计");
        save->setVisible(!protocol && !iso && !periodic && !bus);
    };
    const QVector<QPushButton*> views{trafficToggle,isoToggle,busToggle,statView};
    for(auto toggle:views)connect(toggle,&QPushButton::toggled,this,[=](bool on){
        if(on)for(auto other:views)if(other!=toggle)other->setChecked(false);
        switchView();showStats();
    });
    streams->locate=[this](u64 seq){reveal(seq);};
    connect(streams->profile,&QPushButton::clicked,this,[this]{
        if(busy || !success)return;
        ProfileEditor editor(streamData?streamData->survey:iso::SurveyResult{},streamConfig,this);
        if(editor.exec()!=QDialog::Accepted)return;
        const auto error=replayStreams(editor.formats,{});
        if(!error.isEmpty())QMessageBox::warning(this,"等时配置",error);
    });
    progress->setRange(0,100);progress->setValue(0);progress->setTextVisible(false);progress->setFixedHeight(3);
    body->addWidget(progress);
    auto foot=new QHBoxLayout;foot->setSpacing(13);foot->addWidget(state);
    info->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);foot->addWidget(info,1);foot->addWidget(path);
    body->addLayout(foot);
}


// Wire the independent UI test adapter to the same controls a user sees.
void Scope::bindAgent(){
    ScopeControls c;
    c.work={switchMode,investigation->jump,investigation->back(),investigation->original,investigation->charts,
            investigation->follow,investigation->sessions,investigation->tasks,investigation->evidence,
            [this]{return investigation->describe();}};
    c.start=go;c.stop=stop;c.open=open;c.reset=reset;c.previous=prev;c.next=next;
    c.speed=speed;c.mode=mode;c.pid=pid;c.address=addr;c.endpoint=ep;c.duration=duration;
    c.filter=expr;c.hideSof=hide;c.errors=onlyBad;c.follow=follow;
    c.hideNak=hideNak;
    c.packets=table;c.details=details;c.bytes=dump;c.matchLabel=matches;
    c.toggle=agentToggle;c.banner=actionText;c.report=report;
    c.traffic=trafficToggle;c.trafficQuery=trafficView->search;c.trafficJump=trafficView->jump;
    c.transaction=transaction;c.protocolMode=trafficView->view;c.protocolPage=trafficView->page;
    c.protocolNak=trafficView->omitNak;
    c.protocolFold=trafficView->fold;c.timing=trafficView->timing;
    c.fit=trafficView->fit;c.zoom=trafficView->zoom;
    c.plotSpan=[this]{return trafficView->plotSpan();};
    c.relatedMode=[this]{return trafficView->relatedMode();};
    c.protocolGrid=trafficView->table();c.protocolBack=trafficView->all;
    c.related=trafficView->related;c.protocolSearching=[this]{return trafficView->searching();};
    c.control.setup=trafficView->panel->setup;
    c.control.save=trafficView->panel->save;
    c.control.selected=[this]{
        const auto &d=trafficView->panel->selection();
        return trafficToggle->isChecked() && d?d->json():QJsonObject{};
    };
    c.control.select=[this](u64 seq){
        trafficToggle->setChecked(true);
        trafficView->selectControl(seq);
    };
    c.control.locate=[this](u64 seq){reveal(seq);};
    c.control.trigger=[this](const QString &arg){
        bool valid=false;
        auto seq=arg.toULongLong(&valid);
        auto d=currentDraft();
        if(valid && seq && arg.size()<16 && !arg.startsWith('-'))d.setSetup({setupRecord(seq).fields});
        else d.setSetup(control::Pattern::parse(arg));
        return d.json(speed->currentIndex()==1);
    };
    c.control.apply=[this](const QString &text){applyPolicy(text);};
    c.control.preview=[this](const QString &arg){
        auto report=traffic?traffic->latest():TrafficSnapshot{};
        require(bool(report),"协议索引不可用");
        control::Pattern p;
        if(arg.isEmpty()){
            auto d=currentDraft();
            require(d.source==policy::Source::Setup,"请提供 8 字节模式或先设置 SETUP 触发条件");
            p=d.pattern;
        }else p=control::Pattern::parse(arg);
        auto hits=control::matches(*report,p);
        QJsonArray rows;
        for(auto n:hits.mid(0,512))rows.append(double(n));
        return QJsonObject{{"pattern",p.text()},{"address",p.address},{"count",hits.size()},{"data0",rows}};
    };
    c.control.showPreview=[this](const QJsonObject &result){
        setupPreview=result;
        message(QString("SETUP   %1   ·   匹配 %2 笔").arg(result["pattern"].toString()).arg(result["count"].toInt()));
    };
    c.control.saveImage=[this](const QString &file){
        const auto &detail=trafficView->panel->selection();
        require(bool(detail),"请选择控制传输");exportEvidence(*detail,current,file);
    };
    c.trafficSeq=[this]{return trafficView->selected();};
    c.streams=isoToggle;c.stream=streams->choose;c.warnings=streams->warnings;
    c.profile=streams->profile;
    c.audioTargets=streams->wave->targets;
    c.audio=[this](const AudioAction &action){return streams->wave->apply(action);};
    c.configureStreams=[this](const QString &path,const QJsonArray &value){
        try{
            return replayStreams(path.isEmpty()?iso::parseProfile(value):iso::readProfile(path),path);
        }catch(const Failure &e){return e.text;}
    };
    c.streamCandidates=[this]{
        return success && streamData?streamData->survey.json():QJsonArray{};
    };
    c.policy.back=backToPolicy;
    c.policy.open=policyButton;c.policy.apply=policyEditor->apply;c.policy.cancel=policyEditor->cancel;
    c.policy.presets=policyEditor->presets;c.policy.kind=policyEditor->kind;c.policy.event=policyEditor->events->eventBox;
    c.policy.preview=policyEditor->management->preview;c.policy.estimate=policyEditor->management->estimate;
    for(int i=0;i<=PolicyEditor::Manage;++i)c.policy.tabs.append(policyEditor->tab(i));
    c.policy.page=[this]{return editing()?policyEditor->page():-1;};
    c.policy.hardware=[this]{return hardware;};
    c.policy.previewResult=[this]{return policyEditor->management->result();};
    c.policy.draft=[this]{return policyEditor->draftJson();};
    c.policy.draftError=[this]{return policyEditor->draftError();};
    c.policy.preset=[this]{return hardware.isEmpty()?QString():policyEditor->presetId(hardware);};
    c.policy.submit=[this](const QString &value){
        try{applyPolicy(value);}catch(const Failure &e){throw e.text;}
    };
    c.stats=statView;c.bus=busToggle;
    c.trigger=jumpTrigger;c.events=streams->table;c.locate=streams->jump;c.metric=streams->metric;
    c.session=[this]{return sessionStatus();};
    c.load=[this](const QString &file){load(file);};
    c.select=[this](int row){select(row);};
    c.sequence=[this](int i){return model.row(i).seq;};
    agent=new ScopeAgent(this,c);
}

QJsonObject Scope::sessionStatus() const {
    QJsonObject j{
        {"setupPreview",setupPreview},{"state",state->text()},{"busy",busy},{"ok",success},{"valid",!invalid},
        {"file",current},{"replayError",replayError},{"streamProfile",streamProfile},{"streamConfig",streamConfig},
        {"page",currentPage+1},{"pages",pageCount},{"filterPending",filterTimer.isActive()},
        {"live",busy && session && activeSession()->job.ms>0},{"receiving",busy && session && activeSession()->receiving.load()},
        {"last",stats.last},{"matches",model.rowCount()},{"packets",double(stats.packets)},
        {"busEvents",double(stats.busTotal)},{"blindTicks",double(stats.blindTicks)},
        {"filtered",double(stats.filtered)},{"lost",double(stats.lost)},{"errors",double(stats.errors)},
        {"sliced",double(stats.sliced)},{"summarizedNak",double(stats.summarizedNak)},{"packedNak",double(stats.packedNak)},{"omitted",double(stats.omitted)},
        {"gaps",double(stats.gaps)},{"message",info->text()}
    };
    QJsonArray addresses;
    if(success && streamData)for(int a:streamData->survey.addresses.keys())addresses.append(a);
    j["streamAddresses"]=addresses;
    int n=table->currentIndex().row();
    if(n>=0 && n<model.rowCount()){
        const auto &p=model.row(n);
        j["row"]=n+1;j["seq"]=QString::number(p.seq);j["selectedPid"]=pidName(p.pid);
        j["summary"]=p.summary();j["check"]=p.status();
    }
    j["statRows"]=double(stats.statsRows);j["statsPackets"]=double(stats.statsPackets);
    j["watchCause"]=int(stats.watchCause);
    if(stats.speedMask)j["packetSpeed"]=stats.speedMask==2?"fs":stats.speedMask==4?"hs":"mixed/unknown";
    j["triggerRule"]=stats.triggerRule;
    j["triggerSeq"]=QString::number(stats.triggerSeq);
    streams->status(j);
    return j;
}

void Scope::bind(){
    auto timer=new QTimer(this);
    connect(timer,&QTimer::timeout,this,&Scope::tick);timer->start(100);
    auto scan=new QTimer(this);
    connect(scan,&QTimer::timeout,this,&Scope::refreshDevice);scan->start(2400);
    filterTimer.setSingleShot(true);filterTimer.setInterval(180);
    connect(&filterTimer,&QTimer::timeout,this,&Scope::refilter);
    auto schedule=[this]{filterTimer.start();};
    connect(expr,&QLineEdit::textChanged,this,schedule);
    connect(expr,&QLineEdit::returnPressed,this,&Scope::refilter);
    for(auto box:{pid,addr,ep}) connect(box,QOverload<int>::of(&QComboBox::currentIndexChanged),this,schedule);
    connect(pid,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this](int n){
        if(n==Sof+1) hide->setChecked(false);
        if(n==Nak+1) hideNak->setChecked(false);
    });
    connect(hideNak,&QCheckBox::toggled,this,[this](bool on){
        if(on && pid->currentIndex()==Nak+1)pid->setCurrentIndex(0);
    });
    for(auto b:{hide,hideNak,onlyBad})connect(b,&QCheckBox::toggled,this,schedule);
    connect(mode,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[=](int i){
        using Mode=CapturePolicy::Mode;
        duration->setMaximum(CapturePolicy::maxMs(i?Mode::Filter:Mode::Raw)/1000);
    });
    connect(table->selectionModel(),&QItemSelectionModel::currentRowChanged,this,[=]{showDetails();});
    connect(table,&QTableView::clicked,this,[this]{if(busy) follow->setChecked(false);});
    connect(table->verticalScrollBar(),&QScrollBar::sliderPressed,this,[=]{if(busy)follow->setChecked(false);});
    graph->jump=[this](int i){follow->setChecked(false);select(i);};
    connect(copy,&QPushButton::clicked,this,[this]{
        int n=table->currentIndex().row();
        if(n>=0 && n<model.rowCount()) QApplication::clipboard()->setText(model.row(n).raw.toHex(' ').toUpper());
    });
    connect(prev,&QPushButton::clicked,this,[=]{changePage(-1);});
    connect(next,&QPushButton::clicked,this,[=]{changePage(1);});
    connect(go,&QPushButton::clicked,this,&Scope::start);
    connect(stop,&QPushButton::clicked,this,[=]{
        if(!busy)return;
        activeSession()->stop=true;stop->setEnabled(false);state->setText("正在停止");
        message(activeSession()->job.ms?"正在收尾并写入归档…":"正在取消读取…");
    });
    connect(open,&QPushButton::clicked,this,[=]{
        QString s=QFileDialog::getOpenFileName(this,"打开 USB 抓包",current.isEmpty()?dir:QFileInfo(current).absolutePath(),"USB 归档 (*.uba)");
        if(!s.isEmpty())load(s);
    });
    connect(folder,&QPushButton::clicked,this,[=]{
        auto s=QFileDialog::getExistingDirectory(this,"选择自动保存目录",dir);
        if(!s.isEmpty()){dir=s;QSettings().setValue("captureDir",dir);folder->setToolTip(dir);message("保存到 "+dir);}
    });
    connect(save,&QPushButton::clicked,this,&Scope::savePcap);
    connect(new QShortcut(QKeySequence("Ctrl+F"),this),&QShortcut::activated,this,[=]{if(switchMode->isChecked())return;expr->setFocus();expr->selectAll();});
    connect(new QShortcut(QKeySequence("F5"),this),&QShortcut::activated,this,[this]{if(!switchMode->isChecked())go->click();});
    connect(new QShortcut(QKeySequence("F6"),this),&QShortcut::activated,this,[this]{if(!switchMode->isChecked())stop->click();});
    folder->setToolTip(dir);go->setToolTip("开始并自动保存至 .uba   F5");stop->setToolTip("通知 PS 停止并收完最后一个块   F6");
    save->setToolTip("导出当前页符合 Filter 的包   Ctrl+E");
}
void Scope::refreshDevice(){
    if(busy) return;
    using Status=TransportBackend::Status;
    const auto status=services.backend.status();
    switch(status){
    case Status::Ready: device->setText(QString("●  %1   已连接").arg(services.backend.label));break;
    case Status::Multiple: device->setText("●  多台设备");break;
    case Status::Missing: device->setText("○  未连接  ·  可离线分析");break;
    case Status::Offline: device->setText("○  仅离线分析");break;
    }
    device->setStyleSheet(status==Status::Ready?"color:#65ead3":"color:#ffcf91");
    const bool occupied=status==Status::Ready && InstrumentLock::busy();
    if(occupied)device->setText("●  采集器已占用");
    go->setEnabled(status==Status::Ready && !editing() && !occupied);
}
void Scope::setState(){
    const bool ready=!busy && !editing();
    transaction->setEnabled(ready && success);
    bankRow->setVisible(mode->currentIndex()==1 && !editing());
    policyButton->setEnabled(ready);
    for(auto b:{trafficToggle,busToggle,isoToggle,statView,jumpTrigger})b->setEnabled(!editing());
    open->setEnabled(ready);folder->setEnabled(ready);
    mode->setEnabled(ready);speed->setEnabled(ready);duration->setEnabled(ready);stop->setEnabled(busy);
    statView->setVisible(!busy && success && stats.statsRows);
    if(busy)go->setEnabled(false);else refreshDevice();
    prev->setEnabled(!busy && success && currentPage>0);
    next->setEnabled(!busy && success && currentPage+1<pageCount);
    page->setText(QString("第 %1 页").arg(currentPage+1)+(pageCount?" / "+QString::number(pageCount):""));
    jumpTrigger->setVisible(!busy && success && stats.triggerRule && stats.triggerSeq);
    if(stats.triggerRule)jumpTrigger->setText(QString(stats.watchCause?"定位触发 S%1":"定位触发 R%1").arg(stats.triggerRule));
    save->setEnabled(!busy && !editing() && success && !invalid && model.rowCount());
}
void Scope::message(QString s,bool error){
    if(!invalid || error){
        info->setText(s);info->setToolTip(s);
        info->setStyleSheet(error?"color:#be3041":"color:#536983");
    }
    if(!error)lastInfo=s;
}
void Scope::start(){
    if(busy || editing())return;
    if(InstrumentLock::busy()){message("采集器正由其他任务使用，请先停止或接管",true);return;}
    if(!QDir().mkpath(dir)){message("无法创建归档目录，请重新选择保存位置",true);return;}
    int i=mode->currentIndex();
    auto name=QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+"-"+speed->currentData().toString()+(i?"-filter.uba":"-raw.uba");
    Job j{QDir(dir).filePath(name),duration->value()*1000};
    try{
        if(i==1)j.policy=policy::compile(hardware,speed->currentIndex()==1);
        else j.policy.setFullSpeed(speed->currentIndex()==1);
    }catch(const Failure &e){message(e.text,true);return;}
    launch(j);
}
QString Scope::replayStreams(const QVector<iso::Format> &formats,const QString &source){
    if(busy || !success)return "请先完成归档分析";
    const QFileInfo archive(current);
    if(!archive.isFile() || !archive.isReadable())return "无法读取当前归档";
    try{
        replay=std::make_unique<StreamReplay>(services,current,formats,source);
    }catch(const Failure &e){return e.text;}
    catch(const std::exception &e){return QString::fromLocal8Bit(e.what());}
    replayError.clear();busy=true;
    streams->wave->stop();streams->setEnabled(false);
    state->setText("重新分析");progress->setValue(0);setState();
    message("正在重新分析等时端点…");
    return {};
}
void Scope::launch(const Job &job){
    replayError.clear();streamProfile.clear();streamConfig={};
    trafficView->display({},false);
    streamData.reset();streams->display({},false);
    statView->setChecked(false);statTable->setRowCount(0);
    clearPreview();current=job.path;busy=true;success=false;currentPage=pageCount=0;stats=Stats();
    path->setText(QFontMetrics(path->font()).elidedText(QFileInfo(current).fileName(),Qt::ElideMiddle,270));
    path->setToolTip(QDir::toNativeSeparators(current));
    state->setText(job.ms?"●  采集中":"正在读取");progress->setValue(0);clock->clear();
    model.replace({});showStats();updateTable(true);setState();
    message(job.ms?"自动保存至 "+dir:"校验块并建立页索引…");
    auto run=services.createAnalysis({});
    traffic=std::move(run.traffic);
    streamAnalyzer=std::move(run.streams);
    elapsed.start();session=std::make_shared<Session>(job,std::move(run.sinks),services.backend.opener());
}
void Scope::tick(){
    if(!busy)return;
    bool live=activeSession()->job.ms;
    if(live)clock->setText(QString("%1 s").arg(elapsed.elapsed()/1000.,0,'f',1));
    Update u;
    const bool replacing=bool(replay);
    if(replacing){
        if(!replay->take(u))return;
        progress->setValue(u.percent);
        if(!u.finished)return;
        auto candidate=std::move(replay);
        streams->setEnabled(true);
        if(!u.error.isEmpty()){
            replayError="归档重新分析失败 "+u.error;
            busy=false;progress->setValue(100);state->setText("保留上次结果");
            message(replayError,true);setState();
            if(closing)close();
            return;
        }
        session=std::move(candidate->session);
        traffic=std::move(candidate->run.traffic);
        streamAnalyzer=std::move(candidate->run.streams);
        streamConfig=std::move(candidate->config);
        streamProfile=std::move(candidate->source);
        clearPreview();
        statView->setChecked(false);statTable->setRowCount(0);
    }else if(!session->take(u))return;
    stats=u.stats;model.hz=stats.hz?stats.hz:60000000;
    auto snapshot=streamAnalyzer->latest();
    trafficView->display(traffic->latest(),u.finished && u.error.isEmpty() && stats.last,snapshot,session);
    if(snapshot!=streamData || u.finished){
        streamData=std::move(snapshot);
        streams->display(streamData,u.finished && u.error.isEmpty() && stats.last);
    }
    progress->setValue(u.percent);
    bool reset=replacing || currentPage!=u.page;
    currentPage=u.page;
    if(reset)model.replace(std::move(u.rows),u.trailingNak);else model.add(u.rows,u.trailingNak);
    if(stats.watchCause && stats.triggerSeq)model.highlight(stats.triggerSeq,stats.triggerRule);
    showStats();
    if(!u.finished){
        if(!u.analysisWarnings.isEmpty())message(u.analysisWarnings.join(" · "),true);
        if(reset)setState();
        updateTable(reset);
        return;
    }
    busy=false;success=u.error.isEmpty() && stats.last;
    if(success){
        pageCount=session->pages();
        if(stats.statsRows)showSnapshots();
        const QString rate=stats.speedMask==2?"   FS 12 Mb/s":stats.speedMask==4?"   HS 480 Mb/s":"";
        state->setText((live?QString("已保存"):QString("离线回放"))+rate);
        message(QString("%1   ·   %2 MHz   ·   %3 MiB   ·   %4 个缺口   ·   %5")
              .arg(stats.sliced || stats.packedNak || stats.summarizedNak?
                   QString("截短 %1 · 无损 NAK %2 对 · 汇总 NAK %3 对").arg(stats.sliced).arg(stats.packedNak).arg(stats.summarizedNak):
                   stats.version==2?"UBA2":"RAW").arg(stats.hz/1e6).arg(stats.bytes/1048576.,0,'f',2)
              .arg(stats.gaps).arg(current));
        if(stats.watchCause || stats.statsRows || !stats.counterInfo.isEmpty()){
            QString details;
            if(stats.watchCause)details+=QString("S%1 %2 · tick %3    ").arg(stats.triggerRule).arg(WatchEditor::eventLabel(stats.watchCause&31)).arg(stats.triggerTick);
            if(stats.statsRows)details+=QString("统计 %1 行 · 主动省略 %2 包    ").arg(stats.statsRows).arg(stats.statsPackets);
            if(stats.clipped)details+="容量不足，窗口已缩短    ";
            auto counts=stats.counterInfo.split(' ');
            if(counts.size()==7)details+=QString("代次 %1 · 命中 %2    ").arg(counts[1],counts.mid(2,4).join(" / "));
            auto note=stats.watchNote.split(' ');
            if(note.size()==4)details+="标记 tick "+note[2];
            message(details);
        }
        if(!u.analysisWarnings.isEmpty())message(u.analysisWarnings.join(" · "),true);
    }else{
        state->setText(u.stopped?"已取消":"未完成");
        message(u.error.isEmpty()?"已取消文件读取":u.error,true);
        if(live && QFile::exists(current+".partial"))path->setText("未完成  ·  .partial");
    }
    updateTable(reset);setState();
    if(closing)close();
}
void Scope::reveal(u64 seq){
    if(busy || !session || !success)return;
    trafficToggle->setChecked(false);statView->setChecked(false);busToggle->setChecked(false);
    int target=session->pageFor(seq);
    if(target!=currentPage)changePage(target-currentPage);
    if(target!=currentPage)return;
    follow->setChecked(false);reset->click();hide->setChecked(false);refilter();
    int lo=0,hi=model.rowCount();
    while(lo<hi){
        int mid=lo+(hi-lo)/2;
        if(model.row(mid).seq<seq)lo=mid+1;else hi=mid;
    }
    isoToggle->setChecked(false);
    if(model.rowCount())select(qMin(lo,model.rowCount()-1));
    if(lo>=model.rowCount() || model.row(lo).seq!=seq)message("该位置不含原始包，已定位到相邻记录",true);
}
void Scope::changePage(int offset){
    try{
        auto data=session->readPage(currentPage+offset);
        currentPage+=offset;model.replace(std::move(data),session->trailingNak(currentPage));updateTable(true);setState();
    }catch(const Failure&e){message(e.text,true);}
}
void Scope::refilter(){
    filterTimer.stop();
    Filter f;f.hideSof=hide->isChecked();f.errors=onlyBad->isChecked();
    f.hideNak=hideNak->isChecked();
    f.pid=pid->currentIndex()-1;f.addr=addr->currentIndex()-1;f.ep=ep->currentIndex()-1;
    try{
        f.parse(expr->text());
        if(invalid){invalid=false;message(lastInfo);}
        model.filter=std::move(f);model.rebuild();updateTable(true);
    } catch(const Failure&e){
        invalid=true;message(e.text+"，仍显示上一次有效结果",true);
    }
    expr->setProperty("invalid",invalid);
    expr->style()->unpolish(expr);expr->style()->polish(expr);
    save->setEnabled(!busy && !editing() && success && !invalid && model.rowCount());
}
void Scope::select(int row){
    if(row<0 || row>=model.rowCount())return;
    table->selectRow(row);table->scrollTo(model.index(row,0),QAbstractItemView::PositionAtCenter);
}
void Scope::updateTable(bool reset){
    int n=model.rowCount();
    matches->setText(num(n)+" / "+num(model.packets.size()));
    if(!n || reset || !table->currentIndex().isValid()){
        if(n) select(0);else table->clearSelection();
        showDetails();
    }
    if(busy && session && activeSession()->job.ms && follow->isChecked() && n) {
        table->selectRow(n-1);table->scrollToBottom();
    }
    graph->refresh();
}
void Scope::showSnapshots(){
    statTable->setRowCount(stats.recent.size());
    for(int i=0;i<stats.recent.size();++i){
        const auto &row=stats.recent[i];
        const auto &v=row.columns;
        auto key=v[0];
        QStringList cells{timeMs(row.tick,stats.hz),key==4096?QString("未归类"):
            QString("%1 / EP%2 %3").arg(key&127).arg(key>>7&15).arg(key&2048?"IN":"OUT/SETUP")};
        const bool intervals=std::any_of(v.cbegin()+15,v.cbegin()+21,[](u64 n){return n!=0;});
        for(int j=1;j<9;++j)cells<<(j>=7 && !intervals?QString("—"):num(v[j]));
        for(int j:{9,15}){
            QStringList bins;
            for(int k=j;k<j+6;++k)bins<<QString::number(v[k]);
            cells<<bins.join(" · ");
        }
        if(v.size()==25){
            bool periodic=v[21]!=0;
            cells<<(periodic?num(v[21]):"非周期")<<(periodic?"—":num(v[22]))
                 <<(periodic?"—":num(v[23]))<<(periodic && intervals?num(v[24]):"—");
        }
        for(int col=0;col<cells.size();++col)statTable->setItem(i,col,new QTableWidgetItem(cells[col]));
    }
    statTable->setShowGrid(false);
    for(int j=12;j<16;++j)
        statTable->setColumnHidden(j,std::none_of(stats.recent.cbegin(),stats.recent.cend(),
                [](const Stats::Snapshot &r){return r.columns.size()>21;}));
    statTable->resizeColumnsToContents();
    for(int i=0;i<statTable->columnCount();++i)if(!statTable->isColumnHidden(i))
        statTable->setColumnWidth(i,qMax(64,statTable->columnWidth(i)+16));
    if(!stats.packets)statView->setChecked(true);
}
void Scope::showStats(){
    busToggle->setText(busToggle->isChecked() ? "返回数据包" :
        stats.busTotal || stats.pendingBus.kind ? QString("总线事件 %1").arg(stats.busTotal+(stats.pendingBus.kind?1:0)) : "总线事件");
    busToggle->setStyleSheet(stats.blindTicks?"color:#a85608":"");
    if(busToggle->isChecked())busView->display(stats);
    total->setText(num(stats.total()));kept->setText(num(stats.packets));folded->setText(num(stats.filtered));
    folded->setToolTip(QString("稳定 SOF %1 · LPM %2 组 · 轮询 NAK %3 对（不可逐包恢复）").arg(num(stats.foldedSof),num(stats.lpmGroups),num(stats.summarizedNak)));
    kept->setToolTip(QString("已还原 NAK %1 对 · 截短 %2 个 DATA · 省略载荷 %3 B")
        .arg(num(stats.packedNak),num(stats.sliced),num(stats.omitted)));
    lost->setText(num(stats.lost));err->setText(num(stats.errors));
    lost->setStyleSheet(stats.lost || stats.gaps?"color:#c53b49":"");
    err->setStyleSheet(stats.errors?"color:#c53b49":"");
    folded->setToolTip(QString("SOF  %1     LPM NYET  %2 组").arg(num(stats.foldedSof),num(stats.lpmGroups)));
    lost->setToolTip(QString("共 %1 个缺口，无法计数的缺口不计入已知丢包").arg(stats.gaps));
}


policy::Draft Scope::currentDraft()const{
    require(!busy && !editing(),"请先完成当前采集或策略编辑");
    return hardware.isEmpty()?policy::Draft{}:policy::Draft::parse(hardware);
}
control::Record Scope::setupRecord(u64 packet)const{
    auto snapshot=traffic?traffic->latest():TrafficSnapshot{};
    require(bool(snapshot),"协议索引不可用");
    auto record=control::lookup(*snapshot,packet);
    require(bool(record),"缺少完整的 EP0 SETUP 与关联 8 字节 DATA0，请检查端点、丢包或校验异常");
    return *record;
}
void Scope::editSetup(u64 packet){
    try{
        auto draft=currentDraft();
        auto record=setupRecord(packet);
        draft.setSetup({record.fields});beginPolicy(draft,record);
    }catch(const Failure &e){message(e.text,true);}
}
void Scope::beginPolicy(const policy::Draft &d,std::optional<control::Record> packet){
    policyEditor->begin(d,speed->currentIndex()==1,traffic?traffic->latest():TrafficSnapshot{},
                        success?session:nullptr,stats,packet);
    drafting=true;workspace->hide();policyEditor->show();setState();
}
void Scope::previewPolicyPacket(u64 seq){
    if(!editing() || bookmark || !success || !session)return;
    if(filterTimer.isActive())refilter();
    QPushButton *view=nullptr;
    for(auto b:{trafficToggle,isoToggle,busToggle,statView})if(b->isChecked())view=b;
    bookmark=PacketBookmark{model.filter,expr->text(),pid->currentIndex(),addr->currentIndex(),
        ep->currentIndex(),currentPage,table->currentIndex().row(),table->horizontalScrollBar()->value(),
        table->verticalScrollBar()->value(),hide->isChecked(),hideNak->isChecked(),onlyBad->isChecked(),
        follow->isChecked(),view};
    policyEditor->hide();workspace->show();backToPolicy->show();
    reveal(seq);
}
void Scope::returnToPolicy(){
    if(!bookmark)return;
    const auto saved=std::move(*bookmark);
    bookmark.reset();
    if(saved.page!=currentPage)changePage(saved.page-currentPage);
    expr->setText(saved.expression);
    pid->setCurrentIndex(saved.pid);addr->setCurrentIndex(saved.address);ep->setCurrentIndex(saved.endpoint);
    hide->setChecked(saved.hideSof);hideNak->setChecked(saved.hideNak);
    onlyBad->setChecked(saved.errors);follow->setChecked(saved.follow);
    // Invalid expressions leave the last valid filter in effect.
    model.filter=saved.applied;
    refilter();
    if(invalid){model.rebuild();updateTable(true);}
    if(saved.page==currentPage){
        select(saved.row);
        table->horizontalScrollBar()->setValue(saved.scrollX);
        table->verticalScrollBar()->setValue(saved.scrollY);
    }
    if(saved.view)saved.view->setChecked(true);
    workspace->hide();backToPolicy->hide();policyEditor->show();
}
void Scope::closePolicy(){
    drafting=false;policyEditor->hide();policyEditor->release();
    backToPolicy->hide();workspace->show();setState();
}
void Scope::applyPolicy(const QString &json){
    policy::compile(json,speed->currentIndex()==1);
    hardware=json;clearPreview();mode->setCurrentIndex(1);describePolicy();
    if(editing())closePolicy();
}
void Scope::describePolicy(){
    if(hardware.isEmpty())return;
    try{
        auto p=policy::compile(hardware,speed->currentIndex()==1);
        policySummary->setText(policy::Draft::parse(hardware).summary());
        policySummary->setStyleSheet(p.slices()?"color:#aa5200":"color:#16716b");
    }catch(const Failure &e){policySummary->setText(e.text);policySummary->setStyleSheet("color:#be3041");}
}
void Scope::showDetails(){
    int i=table->currentIndex().row();
    bool valid=i>=0 && i<model.rowCount();
    copy->setEnabled(valid);graph->selected=valid?i:-1;graph->update();
    if(!valid){
        detailTitle->setText("包详情");dump->clear();
        details->setText(model.packets.isEmpty()?"开始采集或拖入 .uba 文件，选择数据包查看协议字段。":"当前页没有匹配的数据包。可更改 Filter 或切换页码。");return;
    }
    auto &p=model.row(i);const auto b=p.raw.constData();int n=p.raw.size();
    if(!busy && !isoToggle->isChecked())streams->highlight(p);
    detailTitle->setText("包详情    #"+QString::number(p.seq));
    QString html="<div style='font-size:16px;color:"+accent(p).name()+"'><b>"+pidName(p.pid)+
        "</b> &nbsp; "+QString::number(p.wireSize())+" B &nbsp; "+(p.speed==2?"HS":p.speed==1?"FS":"")+"</div>";
    html+="<table cellspacing='2' width='100%'>";
    auto field=[&](QString name,QString val){
        html+="<tr><td width='39%' style='color:#61768e'>"+name+"</td><td><b>"+val.toHtmlEscaped()+"</b></td></tr>";
    };
    field("起始时间",timeMs(p.tick,model.hz)+" ms");
    field("时钟计数",QString::number(p.tick));
    field("PID / 校验","0x"+hex(quint8(*b),2)+"    "+p.status());
    if (p.frame>=0)field("帧号",value(p.frame));
    if (p.token>=0){
        field("设备 / 端点",value(p.addr)+"   /   EP "+value(p.ep));
        field("关联 Token",pidName(p.token)+"    #"+QString::number(p.tokenSeq));
    }
    if(p.original){
        field("原有效载荷",QString::number(p.payloadSize())+" B");
        field("保留内容","首尾各 14 B · CRC16 硬件通过");
    }else if(p.data() && n>=3){
        field("有效载荷",QString::number(n-3)+" B");
        field("CRC16","0x"+hex(qFromLittleEndian<quint16>(b+n-2),4));
    }else if(n==3 && (p.tokenPid()||p.pid==Sof || p.pid==Lpm || p.pid==Ext))
        field("CRC5","0x"+hex(quint8(b[2])>>3,2));
    if(p.isSetup()){
        QString name=p.request();
        if(!busy && traffic){
            try{
                if(auto s=traffic->latest())if(auto x=control::lookup(*s,p.seq))name=x->diagnosis.name();
            }catch(const Failure &e){message(e.text,true);}
        }
        field("控制请求",name);
        field("bmRequestType","0x"+hex(quint8(b[1]),2)+(b[1]&128?"   IN":"   OUT"));
        field("bRequest","0x"+hex(quint8(b[2]),2));
        field("wValue","0x"+hex(qFromLittleEndian<quint16>(b+3),4));
        field("wIndex","0x"+hex(qFromLittleEndian<quint16>(b+5),4));
        field("wLength",QString::number(qFromLittleEndian<quint16>(b+7)));
    }
    details->setHtml(html+"</table>");
    QString bytes=QString("<pre style='font-family:%1;font-size:13px;color:#d7e5fa;'>").arg(Theme::fixedFamily());
    for(int off=0;off<n;off+=8){
        bytes+="<span style='color:#88a1c6'>"+hex(off,4)+"</span>  ";
        QString ascii;
        for(int j=off;j<off+8;j++){
            if(j>=n){bytes+="   ";continue;}
            int c=quint8(b[j]);
            bool crc=!p.original && p.data() && n>=3 && j>=n-2;
            auto val=hex(c,2);
            if(!j || crc) val=QString("<span style='color:%1'>%2</span>").arg(!j?"#5cf2cf":"#fac66f",val);
            bytes+=val+" ";ascii+=QChar(c>=32 && c<=126?c:46);
        }
        bytes+=" <span style='color:#8fcbff'>"+ascii.toHtmlEscaped()+"</span>\n";
    }
    if(p.original)bytes+=QString("… 已省略 %1 B …<br>%2  %3").arg(p.omittedPayload())
        .arg(hex(p.suffixOffset(),4),QString(p.suffix.toHex(' ')).toUpper());
    dump->setHtml(bytes+"</pre>");
}
void Scope::savePcap(){
    if(!success || busy || !model.rowCount())return;
    QString file=QFileDialog::getSaveFileName(this,"导出本页筛选结果",current+QString(".p%1.pcapng").arg(currentPage+1),"PCAPNG (*.pcapng)");
    if(file.isEmpty())return;
    if(!file.endsWith(".pcapng",Qt::CaseInsensitive)) file+=".pcapng";
    try{
        exportPcap(file,model.packets,model.visible,model.hz);
        message("已导出 "+num(model.rowCount())+" 个包到 "+file);
    }catch(const Failure &e){message(e.text,true);}
}
void Scope::help(){
    QMessageBox::information(this,"Filter · 显示过滤",
        "条件之间用空格或 && 连接，同一 PID 内用 | 表示任选。输入后自动应用。\n\n"
        "pid=IN|OUT ep=1       端点 1 的 IN 或 OUT 令牌\n"
        "token=SETUP data=80:06       读取描述符\n"
        "addr=5 len>=8       设备 5，载荷至少 8 字节\n"
        "req=GET_DESCRIPTOR       按 SETUP 请求名\n"
        "55 53 ?? 43       在原始字节中搜索，?? 匹配任意字节\n"
        "inferred      仅由上位机推断的令牌关联，超出硬件时序范围\n"
        "trigger       当前页首次硬件触发的令牌，跨页请点定位触发\n"
        "pid!=NAK       仅排除 NAK 应答。勾选“隐藏 NAK 事务”可一起隐藏关联请求和数据。\n\n"
        "len 为 DATA 载荷长度，bytes 含 PID 和 CRC。可用 seq、frame、check、hex、data 等字段。"
        "选择 SOF 时请取消隐藏 SOF。硬件已汇总的包无法逐包还原。\n\n"
        "F5 开始   F6 停止   Ctrl+F 过滤   Ctrl+O 打开   Ctrl+E 导出当前页");
}
} // namespace
int showScope(QApplication &app){
    Theme::apply(app);
    Scope scope(desktopServices());
    auto args=app.arguments();
    bool agent=args.removeAll("--agent")>0;
    if(agent || args.contains("--preview"))scope.setAttribute(Qt::WA_ShowWithoutActivating);
    scope.show();
    if(agent)scope.enableAgent();
    if(args.size()>1)scope.load(args[1]);
    if(args.size()==4 && args[2]=="--preview") scope.preview(args[3]);
    return app.exec();
}
