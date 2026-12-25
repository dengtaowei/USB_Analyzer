#include "scope.h"
#include "scopeagent.h"
#include "packetview.h"
#include "session.h"
#include "transport.h"
#include "filter.h"
#include <QtWidgets>
#include <QtEndian>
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
    PacketTable model;
    QTableView *table=new QTableView;
    Timeline *graph=new Timeline(&model);
    QComboBox *mode=new QComboBox,*pid=new QComboBox,*addr=new QComboBox,*ep=new QComboBox;
    QSpinBox *duration=new QSpinBox;
    QLineEdit *expr=new QLineEdit;
    QCheckBox *hide=new QCheckBox("隐藏 SOF"),*onlyBad=new QCheckBox("仅异常"),*follow=new QCheckBox("跟随");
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
    std::unique_ptr<Session> session;
    QString dir,current,lastInfo;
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
    void tick();
    void savePcap();
    void start();
    void launch(const Job &job);
    void message(QString s,bool error=false);
    void help();
public:
    explicit Scope(){
        setWindowTitle("USB Scope   ·   USB 2.0 协议分析仪");
        setWindowIcon(pulseIcon());setMinimumSize(1150,710);resize(1470,885);
        auto area=QGuiApplication::primaryScreen()->availableGeometry();
        resize(qMin(width(),area.width()-24),qMin(height(),area.height()-44));
        dir=QSettings().value("captureDir",QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)+"/USB Scope").toString();
        layoutUi();bind();bindAgent();refreshDevice();setState();refilter();
        message("已就绪，连接分析仪后开始采集，或打开 .uba 文件");
        setAcceptDrops(true);
    }
    void load(const QString &name){if(!busy) launch({QFileInfo(name).absoluteFilePath(),0,false});}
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
            closing=true;session->stop=true;e->ignore();message("等待板端收尾并保存归档…");return;
        }
        e->accept();
    }
    void dragEnterEvent(QDragEnterEvent *e) override{
        if(!busy && e->mimeData()->hasUrls() && e->mimeData()->urls().first().toLocalFile().endsWith(".uba",Qt::CaseInsensitive)) e->acceptProposedAction();
    }
    void dropEvent(QDropEvent *e) override{load(e->mimeData()->urls().first().toLocalFile());}
};


void Scope::layoutUi(){
    auto root=new QWidget;root->setObjectName("root");setCentralWidget(root);
    auto column=new QVBoxLayout(root);column->setContentsMargins(0,0,0,0);column->setSpacing(0);
    auto head=bar(column,"head",18,10);
    auto mark=text("");mark->setPixmap(windowIcon().pixmap(31,31));head->addWidget(mark);
    head->addWidget(text("USB Scope","brand"));head->addSpacing(8);
    head->addWidget(text("USB 2.0  协议分析仪","sub"));head->addSpacing(14);
    actionText->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    head->addWidget(actionText,1);
    head->addWidget(device);head->addSpacing(6);head->addWidget(text("PL  /  USB3300    ·    PS  /  USB0","sub"));
    head->addSpacing(8);head->addWidget(report);head->addWidget(agentToggle);
    auto body=new QVBoxLayout;body->setContentsMargins(12,11,12,8);body->setSpacing(9);column->addLayout(body,1);
    auto tools=bar(body,"toolbar",12,9);
    mode->addItems({"RAW  原始包","IDLE  硬件过滤"});
    mode->setToolTip("RAW 记录全量包。IDLE 由 PL 汇总稳定 SOF 和重复 LPM NYET。");
    duration->setRange(1,3600);duration->setValue(60);duration->setSuffix(" 秒");duration->setMinimumWidth(90);
    tools->addWidget(go);tools->addWidget(stop);tools->addSpacing(10);
    tools->addWidget(text("模式","hint"));tools->addWidget(mode);
    tools->addWidget(text("时长上限","hint"));tools->addWidget(duration);
    tools->addWidget(clock);tools->addStretch();tools->addWidget(folder);tools->addWidget(open);tools->addWidget(save);
    open->setShortcut(QKeySequence::Open);save->setShortcut(QKeySequence("Ctrl+E"));
    auto met=bar(body,"metrics",18,10);
    auto metric=[=](QString label,QLabel *v){
        auto m=new QVBoxLayout;m->setSpacing(3);m->addWidget(text(label,"hint"));m->addWidget(v);
        met->addLayout(m);met->addSpacing(19);
    };
    metric("总包数",total);metric("归档包",kept);metric("硬件汇总",folded);metric("已知丢包",lost);metric("异常包",err);
    met->addSpacing(12);met->addWidget(text("页内分布","hint"));met->addWidget(graph,1);
    auto filters=bar(body,"filter",12,9);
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
        expr->clear();onlyBad->setChecked(false);hide->setChecked(true);refilter();
    });
    filters->addWidget(text("FILTER","tag"));filters->addWidget(expr,1);filters->addWidget(tips);
    filters->addWidget(pid);filters->addWidget(addr);filters->addWidget(ep);
    filters->addWidget(hide);filters->addWidget(onlyBad);filters->addWidget(reset);
    auto split=new QSplitter;split->setHandleWidth(9);split->setChildrenCollapsible(false);
    auto left=new QWidget;auto list=new QVBoxLayout(left);list->setContentsMargins(0,0,0,0);list->setSpacing(0);
    auto strip=bar(list,"strip",10,3);
    strip->addWidget(text("数据包","title"));strip->addWidget(matches);strip->addStretch();
    strip->addWidget(follow);strip->addSpacing(8);strip->addWidget(prev);strip->addWidget(page);strip->addWidget(next);
    prev->setFixedWidth(32);next->setFixedWidth(32);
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
    body->addWidget(split,1);
    progress->setRange(0,100);progress->setValue(0);progress->setTextVisible(false);progress->setFixedHeight(3);
    body->addWidget(progress);
    auto foot=new QHBoxLayout;foot->setSpacing(13);foot->addWidget(state);
    info->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);foot->addWidget(info,1);foot->addWidget(path);
    body->addLayout(foot);
}


// Wire the independent UI test adapter to the same controls a user sees.
void Scope::bindAgent(){
    ScopeControls c;
    c.start=go;c.stop=stop;c.open=open;c.reset=reset;c.previous=prev;c.next=next;
    c.mode=mode;c.pid=pid;c.address=addr;c.endpoint=ep;c.duration=duration;
    c.filter=expr;c.hideSof=hide;c.errors=onlyBad;c.follow=follow;
    c.packets=table;c.details=details;c.bytes=dump;c.matchLabel=matches;
    c.toggle=agentToggle;c.banner=actionText;c.report=report;
    c.session=[this]{return sessionStatus();};
    c.load=[this](const QString &file){load(file);};
    c.select=[this](int row){select(row);};
    c.sequence=[this](int i){return model.row(i).seq;};
    agent=new ScopeAgent(this,c);
}

QJsonObject Scope::sessionStatus() const {
    QJsonObject j{
        {"state",state->text()},{"busy",busy},{"ok",success},{"valid",!invalid},
        {"file",current},{"page",currentPage+1},{"pages",pageCount},{"filterPending",filterTimer.isActive()},
        {"live",busy && session && session->job.ms>0},{"receiving",busy && session && session->receiving.load()},
        {"last",stats.last},{"matches",model.rowCount()},{"packets",double(stats.packets)},
        {"filtered",double(stats.filtered)},{"lost",double(stats.lost)},{"errors",double(stats.errors)},
        {"gaps",double(stats.gaps)},{"message",info->text()}
    };
    int n=table->currentIndex().row();
    if(n>=0 && n<model.rowCount()){
        const auto &p=model.row(n);
        j["row"]=n+1;j["seq"]=QString::number(p.seq);j["selectedPid"]=pidName(p.pid);
        j["summary"]=p.summary();j["check"]=p.status();
    }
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
    });
    for(auto b:{hide,onlyBad})connect(b,&QCheckBox::toggled,this,schedule);
    connect(mode,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[=](int i){duration->setMaximum(i?43200:3600);});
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
        session->stop=true;stop->setEnabled(false);state->setText("正在停止");
        message(session->job.ms?"正在收尾并写入归档…":"正在取消读取…");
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
    connect(new QShortcut(QKeySequence("Ctrl+F"),this),&QShortcut::activated,this,[=]{expr->setFocus();expr->selectAll();});
    connect(new QShortcut(QKeySequence("F5"),this),&QShortcut::activated,go,&QPushButton::click);
    connect(new QShortcut(QKeySequence("F6"),this),&QShortcut::activated,stop,&QPushButton::click);
    folder->setToolTip(dir);go->setToolTip("开始并自动保存至 .uba   F5");stop->setToolTip("通知 PS 停止并收完最后一个块   F6");
    save->setToolTip("导出当前页符合 Filter 的包   Ctrl+E");
}
void Scope::refreshDevice(){
    if(busy) return;
    int n=deviceCount();
    device->setText(n==1?"●  NAV7020   已连接":n?"●  多台设备":"○  未连接  ·  可离线分析");
    device->setStyleSheet(n==1?"color:#65ead3":"color:#ffcf91");
    go->setEnabled(n==1);
}
void Scope::setState(){
    for(auto w:{open,folder})w->setEnabled(!busy);
    mode->setEnabled(!busy);duration->setEnabled(!busy);stop->setEnabled(busy);
    if(busy)go->setEnabled(false);else refreshDevice();
    prev->setEnabled(!busy && success && currentPage>0);
    next->setEnabled(!busy && success && currentPage+1<pageCount);
    page->setText(QString("第 %1 页").arg(currentPage+1)+(pageCount?" / "+QString::number(pageCount):""));
    save->setEnabled(!busy && success && !invalid && model.rowCount());
}
void Scope::message(QString s,bool error){
    if(!invalid || error){
        info->setText(s);info->setToolTip(s);
        info->setStyleSheet(error?"color:#be3041":"color:#536983");
    }
    if(!error)lastInfo=s;
}
void Scope::start(){
    if(busy)return;
    if(!QDir().mkpath(dir)){message("无法创建归档目录，请重新选择保存位置",true);return;}
    auto name=QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+(mode->currentIndex()?"-idle.uba":"-raw.uba");
    launch({QDir(dir).filePath(name),duration->value()*1000,mode->currentIndex()==1});
}
void Scope::launch(const Job &job){
    current=job.path;busy=true;success=false;currentPage=pageCount=0;stats=Stats();
    path->setText(QFontMetrics(path->font()).elidedText(QFileInfo(current).fileName(),Qt::ElideMiddle,270));
    path->setToolTip(QDir::toNativeSeparators(current));
    state->setText(job.ms?"●  采集中":"正在读取");progress->setValue(0);clock->clear();
    model.replace({});showStats();updateTable(true);setState();
    message(job.ms?"自动保存至 "+dir:"校验块并建立页索引…");
    elapsed.start();session=std::make_unique<Session>(job);
}
void Scope::tick(){
    if(!busy)return;
    bool live=session->job.ms;
    if(live)clock->setText(QString("%1 s").arg(elapsed.elapsed()/1000.,0,'f',1));
    Update u;
    if(!session->take(u)) return;
    stats=u.stats;model.hz=stats.hz?stats.hz:60000000;
    progress->setValue(u.percent);
    bool reset=currentPage!=u.page;
    currentPage=u.page;
    if(reset)model.replace(std::move(u.rows));else model.add(u.rows);
    showStats();
    if(!u.finished){
        if(reset)setState();
        updateTable(reset);
        return;
    }
    busy=false;success=u.error.isEmpty() && stats.last;
    if(success){
        pageCount=session->pages();
        state->setText(live?"已保存":"离线回放");
        message(QString("%1   ·   %2 MHz   ·   %3 MiB   ·   %4 个缺口   ·   %5")
              .arg(stats.version==2?"IDLE":"RAW").arg(stats.hz/1e6).arg(stats.bytes/1048576.,0,'f',2)
              .arg(stats.gaps).arg(current));
    }else{
        state->setText(u.stopped?"已取消":"未完成");
        message(u.error.isEmpty()?"已取消文件读取":u.error,true);
        if(live && QFile::exists(current+".partial"))path->setText("未完成  ·  .partial");
    }
    updateTable(reset);setState();
    if(closing)close();
}
void Scope::changePage(int offset){
    try{
        auto data=session->readPage(currentPage+offset);
        currentPage+=offset;model.replace(std::move(data));updateTable(true);setState();
    }catch(const Failure&e){message(e.text,true);}
}
void Scope::refilter(){
    filterTimer.stop();
    Filter f;f.hideSof=hide->isChecked();f.errors=onlyBad->isChecked();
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
    save->setEnabled(!busy && success && !invalid && model.rowCount());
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
    if(busy && session && session->job.ms && follow->isChecked() && n) {
        table->selectRow(n-1);table->scrollToBottom();
    }
    graph->refresh();
}
void Scope::showStats(){
    total->setText(num(stats.total()));kept->setText(num(stats.packets));folded->setText(num(stats.filtered));
    lost->setText(num(stats.lost));err->setText(num(stats.errors));
    lost->setStyleSheet(stats.lost || stats.gaps?"color:#c53b49":"");
    err->setStyleSheet(stats.errors?"color:#c53b49":"");
    folded->setToolTip(QString("SOF  %1     LPM NYET  %2 组").arg(num(stats.foldedSof),num(stats.lpmGroups)));
    lost->setToolTip(QString("共 %1 个缺口，无法计数的缺口不计入已知丢包").arg(stats.gaps));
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
    detailTitle->setText("包详情    #"+QString::number(p.seq));
    QString html="<div style='font-size:16px;color:"+accent(p).name()+"'><b>"+pidName(p.pid)+
        "</b> &nbsp; "+QString::number(n)+" B &nbsp; "+(p.speed==2?"HS":p.speed==1?"FS":"")+"</div>";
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
    if(p.data() && n>=3){
        field("有效载荷",QString::number(n-3)+" B");
        field("CRC16","0x"+hex(qFromLittleEndian<quint16>(b+n-2),4));
    }else if(n==3 && (p.tokenPid()||p.pid==Sof || p.pid==Lpm || p.pid==Ext))
        field("CRC5","0x"+hex(quint8(b[2])>>3,2));
    if(p.isSetup()){
        field("控制请求",p.request());
        field("bmRequestType","0x"+hex(quint8(b[1]),2)+(b[1]&128?"   IN":"   OUT"));
        field("bRequest","0x"+hex(quint8(b[2]),2));
        field("wValue","0x"+hex(qFromLittleEndian<quint16>(b+3),4));
        field("wIndex","0x"+hex(qFromLittleEndian<quint16>(b+5),4));
        field("wLength",QString::number(qFromLittleEndian<quint16>(b+7)));
    }
    details->setHtml(html+"</table>");
    QString bytes="<pre style='font-family:Consolas;font-size:13px;color:#d7e5fa;'>";
    for(int off=0;off<n;off+=8){
        bytes+="<span style='color:#88a1c6'>"+hex(off,4)+"</span>  ";
        QString ascii;
        for(int j=off;j<off+8;j++){
            if(j>=n){bytes+="   ";continue;}
            int c=quint8(b[j]);
            bool crc=p.data() && n>=3 && j>=n-2;
            auto val=hex(c,2);
            if(!j || crc) val=QString("<span style='color:%1'>%2</span>").arg(!j?"#5cf2cf":"#fac66f",val);
            bytes+=val+" ";ascii+=QChar(c>=32 && c<=126?c:46);
        }
        bytes+=" <span style='color:#8fcbff'>"+ascii.toHtmlEscaped()+"</span>\n";
    }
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
        "pid!=NAK error       排除 NAK，仅看异常\n\n"
        "len 为 DATA 载荷长度，bytes 含 PID 和 CRC。可用 seq、frame、check、hex、data 等字段。"
        "选择 SOF 时请取消隐藏 SOF。硬件已汇总的包无法逐包还原。\n\n"
        "F5 开始   F6 停止   Ctrl+F 过滤   Ctrl+O 打开   Ctrl+E 导出当前页");
}
} // namespace
int showScope(QApplication &app){
    app.setStyle("Fusion");
    QFile style(":/ui/theme.qss");
    if(style.open(QIODevice::ReadOnly)) app.setStyleSheet(QString::fromUtf8(style.readAll()));
    Scope scope;
    auto args=app.arguments();
    bool agent=args.removeAll("--agent")>0;
    if(agent || args.contains("--preview"))scope.setAttribute(Qt::WA_ShowWithoutActivating);
    scope.show();
    if(agent)scope.enableAgent();
    if(args.size()>1)scope.load(args[1]);
    if(args.size()==4 && args[2]=="--preview") scope.preview(args[3]);
    return app.exec();
}
