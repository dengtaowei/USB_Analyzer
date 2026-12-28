#include "view.h"
#include <cmath>
namespace scopeui {
using namespace uba;
using namespace uba::iso;
static QString digits(u64 n){return QLocale(QLocale::English).toString(n);}
static QString decimal(double n,int precision=2){return QString::number(n,'f',precision);}
static QString label(const QString &code){
    static const QMap<QString,QString> names={
        {"AE_PRIORITY","曝光优先级"},{"AE_MODE","曝光模式"},{"EXPOSURE","曝光时长"},
        {"SAMPLE_RATE","设置采样率"},{"CLOCK_RATE","设置时钟"},{"MUTE","静音控制"},{"VOLUME","音量控制"},
        {"AUDIO_PARTIAL","部分采样窗口"},{"PCM_VARIATION","采样数微调"},
        {"FRAME","视频帧"},{"FRAME_LONG","帧间隔偏长"},{"FRAME_ERROR","视频帧异常"},{"FRAME_PARTIAL","帧边界不完整"},
        {"UVC_HEADER","无效视频头"},{"UVC_ERR","设备报错"},{"REPEATED_FID","FID 重复"},
        {"ZLP_START","启动零长包"},{"ZLP_RUN","运行零长包"},{"ZLP_UNKNOWN","零长包 · 未确认"},
        {"AUDIO_WINDOW","采样率窗口"},{"FEEDBACK","时钟反馈"},{"PCM_SIZE","采样数偏离"},{"PCM_ALIGNMENT","采样不对齐"},
        {"PCM_ZERO","全零采样"},{"NO_TOKEN","未见调度"},{"NO_RESPONSE","未见响应"},{"NO_OUT_DATA","未见 OUT 数据"},
        {"CADENCE","服务间隔偏离"},{"RESYNC","重新同步"},{"CAPTURE_GAP","采集不连续"},{"FILTERED","硬件已汇总"},
        {"SUSPEND_RESUME","挂起与恢复"},{"SUSPEND","挂起"},{"RESUME","恢复"},
        {"HS_BLIND","高速接收盲区"},{"RESET_CANDIDATE","复位候选"},{"SOF_GAP","SOF 间断"},
        {"CLOCK_LOSS","时钟丢失"},{"TRUNCATED","记录截断"},
        {"CAPTURE_EDGE","采集边界"},{"RESET","总线复位"},{"PID_SEQUENCE","事务顺序异常"},{"INVALID_DATA","事务异常"},
        {"PACKET_ERROR","包校验异常"},{"SERVICE","服务开始"},{"NO_SOF","未观察到 SOF"}};
    return names.value(code,code);
}
class EventModel final:public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;
    QVector<Event> rows;
    u64 hz=1;
    void load(const Stream *s,u64 frequency,bool warnings){
        beginResetModel();rows.clear();hz=qMax<u64>(1,frequency);
        if(s)for(auto &e:s->events)if(!warnings || e.warning)rows.append(e);
        endResetModel();
    }
    int rowCount(const QModelIndex & ={}) const override{return rows.size();}
    int columnCount(const QModelIndex & ={}) const override{return 8;}
    QVariant headerData(int i,Qt::Orientation o,int role)const override{
        static QStringList titles={"时间  s","事件","帧 / μ帧","起始包","结束包","数值","间隔 ms","依据"};
        return o==Qt::Horizontal && role==Qt::DisplayRole?titles.value(i):QVariant{};
    }
    QVariant data(const QModelIndex &idx,int role)const override{
        if(!idx.isValid() || idx.row()>=rows.size())return {};
        auto &e=rows[idx.row()];int i=idx.column();
        if(role==Qt::TextAlignmentRole)return int((i==1||i==7?Qt::AlignLeft:Qt::AlignRight)|Qt::AlignVCenter);
        if(role==Qt::ForegroundRole && i==1)return QColor(e.warning?"#ae5411":"#00776f");
        if(role==Qt::ToolTipRole)return e.code+"  ·  SOF #"+QString::number(e.sof)+"  "+e.note;
        if(role!=Qt::DisplayRole)return {};
        switch(i){
        case 0:return decimal(double(e.tick)/hz,6);
        case 1:return label(e.code);
        case 2:return e.frame<0?"—":QString::number(e.frame)+" / "+(e.micro<0?"?":QString::number(e.micro));
        case 3:return QString::number(e.seq);
        case 4:return e.endSeq?QString::number(e.endSeq):QString("—");
        case 5:return QString::number(e.amount,'g',8)+(e.code.startsWith("FRAME")?" B":
                (e.code.startsWith("AUDIO_") || e.code.endsWith("_RATE") || e.code=="FEEDBACK")?" Hz":"");
        case 6:return e.deltaMs>0?decimal(e.deltaMs,3):QString("—");
        default:return e.note;
        }
    }
};

class Series final:public QWidget{
public:
    QVector<Point> points;
    QVector<QPair<u64,QString>> controls;
    QString unit;
    u64 hz=1,marker=0;
    std::function<void(u64)> select;
    QRect plot()const {return rect().adjusted(82,13,-24,-25);}
    int x(u64 t) const{
        auto a=plot();
        if(t<=points.first().tick)return a.left();
        if(t>=points.last().tick)return a.right();
        return a.left()+qRound((a.width()-1)*double(t-points.first().tick)/(points.last().tick-points.first().tick));
    }
    void mousePressEvent(QMouseEvent *m)override{
        if(points.isEmpty())return;
        int best=INT_MAX;u64 seq=0;
        for(auto &p:points){
            auto dx=qAbs(m->x()-x(p.tick));
            if(dx<best){best=dx;seq=p.seq;}
        }
        if(select && seq)select(seq);
    }
    void paintEvent(QPaintEvent *)override{
        QPainter p(this);p.fillRect(rect(),QColor("#f6f9fc"));p.setRenderHint(QPainter::Antialiasing);
        auto a=plot();
        double hi=0,lo=1e18;
        for(auto &v:points)if(v.valid){hi=qMax(hi,v.rate);lo=qMin(lo,v.rate);}
        p.setPen(QColor("#586e89"));
        if(lo>hi){p.drawText(rect(),Qt::AlignCenter,"尚无连续的有效测量窗口");return;}
        const double margin=qMax(0.5,(hi-lo)*.12);
        hi+=margin;lo=qMax(0.,lo-margin);
        for(int i=0;i<=2;i++){
            int y=a.bottom()-(a.height()-1)*i/2;
            p.setPen(QColor("#d5e1ef"));p.drawLine(a.left(),y,a.right(),y);
            p.setPen(QColor("#506884"));p.drawText(QRect(1,y-10,74,20),Qt::AlignVCenter|Qt::AlignRight,decimal(lo+(hi-lo)*i/2,1));
        }
        p.drawText(a.left(),height()-6,decimal(double(points.first().tick)/hz,3)+" s");
        p.drawText(QRect(a.left(),height()-22,a.width(),22),Qt::AlignCenter,unit);
        p.drawText(QRect(a.left(),height()-22,a.width(),22),Qt::AlignVCenter|Qt::AlignRight,decimal(double(points.last().tick)/hz,3)+" s");
        bool connected=false;QPoint last;
        for(auto &v:points){
            int xx=x(v.tick);
            if(!v.valid){
                connected=false;p.setPen(QPen(QColor("#cf6028"),1,Qt::DashLine));
                p.drawLine(xx,a.top(),xx,a.bottom());continue;
            }
            QPoint n(xx,a.bottom()-qRound((v.rate-lo)*(a.height()-1)/(hi-lo)));
            p.setPen(QPen(QColor("#038d85"),2));if(connected)p.drawLine(last,n);
            if(points.size()<70){p.setBrush(QColor("#038d85"));p.drawEllipse(n,3,3);}
            last=n;connected=true;
        }
        for(auto &e:controls){
            if(e.first<points.first().tick || e.first>points.last().tick)continue;
            int xx=x(e.first);
            p.setPen(QPen(QColor("#9952b7"),1,Qt::DashLine));p.drawLine(xx,a.top(),xx,a.bottom());
            auto box=QRect(qBound(a.left(),xx+6,a.right()-108),a.center().y()-11,108,22);
            p.fillRect(box,QColor("#f4edff"));p.drawText(box,Qt::AlignCenter,e.second);
        }
        if(marker){
            p.setPen(QPen(QColor("#3763d4"),1,Qt::DashLine));
            p.drawLine(x(marker),a.top(),x(marker),a.bottom());
        }
    }
};
static QString audioDetails(const Stream &s){
    auto &a=s.audio;
    QString out="<p><b>音频定位</b></p>";
    auto link=[&](u64 seq,QString name){
        if(seq)out+=QString("<a href='packet:%1'>%2 #%1</a>　").arg(seq).arg(name.toHtmlEscaped());
    };
    link(s.first,"令牌");link(a.timing.firstData,"DATA");link(a.timing.firstPcm,"有效 PCM");
    for(const auto &g:a.pcm.firstByReason)if(g.reason.startsWith("ZLP_")){
        out+="<br>";link(g.first,label(g.reason));link(g.last,"DATA");
    }
    out+="<p><b>设备控制记录</b>　接口关联需核对</p>";
    for(auto value:a.controls.historyJson(s.fmt)){
        auto o=value.toObject();
        auto code=o["code"].toString();
        link(u64(o["seq"].toDouble()),code);
        auto status=o["status"].toString();
        out+=(o["action"]=="read"?"读回 ":"写入 ")+status;
        if(o.contains("interface"))out+=QString(" IF%1").arg(o["interface"].toInt());
        if(o.contains("alt"))out+=QString(" Alt %1").arg(o["alt"].toInt());
        if(o.contains("entity"))out+=QString(" 单元 %1 · %2").arg(o["entity"].toInt())
            .arg(o["channel"].toInt()?QString("声道 %1").arg(o["channel"].toInt()):"主通道");
        if(o["mapping"]=="unconfirmed")out+=" (映射未确认)";
        if(o.contains("raw")){
            out+=" "+o["attribute"].toString()+" "+QString::number(o["raw"].toDouble(),'g',10);
            if(o.contains("db"))out+=" / "+decimal(o["db"].toDouble())+" dB";
        }
        for(auto r:o["ranges"].toArray()){
            auto v=r.toObject();
            out+=QString("<br>范围 %1 – %2 · 步进 %3").arg(v["min"].toDouble()).arg(v["max"].toDouble()).arg(v["resolution"].toDouble());
        }
        out+="<br>";
    }
    return out;
}
static QString describe(const Report &r,const Stream &s){
    auto &f=s.fmt;
    QString out="<table width='100%' cellspacing='3'>";
    auto line=[&](QString k,QString v){out+="<tr><td width='44%' style='color:#536b89'>"+k+"</td><td><b>"+v.toHtmlEscaped()+"</b></td></tr>";};
    auto pair=[&](QString k,u64 a,u64 b){line(k,digits(a)+" / "+digits(b));};
    line("来源",f.manual?"手动指定":"EP0 配置");
    line("服务周期",QString(f.speed==2?"HS":"FS")+" · "+QString::number(1e6*f.period()/f.quantum())+" μs");
    line("单周期上限",QString("%1 × %2 B").arg(f.transactions).arg(f.maxPacket));
    pair("Token / 有效数据包",s.tokens,s.packets);
    line("载荷字节",digits(s.bytes));
    if(s.sliced)line("截短包 · 仅首尾",digits(s.sliced));
    pair("未见调度 / 数据",s.missing,s.noData);
    pair("异常 / 未确认区间",s.invalid,s.uncertain);
    line("零长包总数",digits(s.zlpCount()));
    line("启动 / 运行 / 未确认",QString("%1 / %2 / %3").arg(s.startZlp).arg(s.runZlp).arg(s.unknownZlp));
    if(f.kind==Kind::Video){
        line("协商格式",f.encoding+" "+(f.width?QString("%1 × %2").arg(f.width).arg(f.height):"未获取"));
        if(f.frame100ns)line("协商帧率",decimal(1e7/f.frame100ns)+" FPS");
        line("实测平均",s.rateTicks?decimal(s.rate(r.hz),3)+" FPS":"—");
        line("完整帧",digits(s.frames));
        pair("异常帧 / 不完整帧",s.damaged,s.partial);
        pair("间隔偏长 / ERR",s.slow,s.deviceErrors);
        line("最长间隔",decimal(s.maxIntervalMs,3)+" ms");
        pair("含 PTS / SCR",s.pts,s.scr);
        line("仅含视频头",digits(s.headerOnly));
    }else if(f.kind==Kind::Audio){
        line("格式",f.pcm?QString("PCM %1ch · %2b / %3B").arg(f.channels).arg(f.bits).arg(f.slot):"未确认 PCM");
        line("同步方式",f.sync<0?"未知":QStringList{"无","异步","自适应","同步"}.value(f.sync)+(f.usage==2?" · 隐式反馈":""));
        line("标称采样率",f.rate?digits(f.rate)+" Hz":"未知");
        line("相邻服务 · 总线",s.busTicks?decimal(s.nominalRate(),3)+" Hz":"—");
        line("相邻服务 · 时钟",s.rateTicks?decimal(s.rate(r.hz),3)+" Hz":"—");
        auto &a=s.audio;
        line("结构采样帧 / 可还原",digits(s.samples)+" / "+digits(a.pcm.frames));
        pair("校验失败 / 采集缺口",a.timing.checksumErrors,a.timing.captureGaps);
        if(a.timing.captureGaps)line("缺口区间",digits(a.timing.captureBreaks));
        if(a.timing.unanchoredServices)line("无 SOF 关联",QString("%1 次服务 · %2 帧，未计入速率")
            .arg(digits(a.timing.unanchoredServices),digits(a.timing.unanchoredFrames)));
        if(!a.error.isEmpty())line("格式",a.error);
        if(a.timing.leading){
            QString hint=digits(a.timing.leading)+" 个，已计入全程";
            if(f.rate && !(u64(f.rate)*f.period()%f.quantum()))
                hint+=QString(" · 标称 %1 帧").arg(a.timing.leading*f.rate*f.period()/f.quantum());
            line("首个 PCM 前零长",hint);
        }
        for(auto p:{&a.timing.full,&a.timing.active}){
            if(!p->cycles)continue;
            auto rate=p->json(f,r.hz);
            line(p==&a.timing.full?"全程总线":"有效段总线",decimal(rate["bus_hz"].toDouble(),3)+" Hz");
            line("范围 / 周期",QString("#%1–%2 / %3").arg(p->first).arg(p->last).arg(p->cycles));
            if(p->ticks)line("分析仪时钟",decimal(rate["measured_hz"].toDouble(),3)+" Hz");
        }
        if(a.timing.activation){
            auto latency=[&](QString name,u64 t){if(t>=a.timing.activationTick)line(name,decimal(double(t-a.timing.activationTick)*1000/r.hz,3)+" ms");};
            latency("启流 → 令牌",a.timing.firstTokenTick);latency("启流 → DATA",a.timing.firstDataTick);latency("启流 → PCM",a.timing.firstPcmTick);
        }else line("启流边界","未知");
        const auto state=a.controls.stateJson(f);
        auto master=[&](QString key){
            auto value=state.value(key);
            if(!value.isDouble())return QString("未知");
            if(key=="mute")return value.toInt()?QString("已静音"):QString("已解除");
            return QString("%1 · %2 dB").arg(value.toInt()).arg(value.toDouble()/256.);
        };
        line("设备主通道静音",master("mute"));line("设备主通道音量",master("volume"));line("设备输入增益",master("gain"));
        pair("全零 / 未对齐",s.allZero,s.misaligned);
    }else if(f.kind==Kind::Feedback)line("最近反馈",decimal(s.feedbackHz,3)+" Hz");
    if(r.sofTicks)line("SOF 相对频偏",decimal(r.sofPpm())+" ppm");
    line("已省略事件",digits(s.omitted));
    out+="</table>";
    if(f.kind==Kind::Audio)out+=audioDetails(s);
    out+="<p style='color:#426285'><b>包长分布</b>　字节 / 次数</p>";
    QVector<QPair<u64,int>> frequent;
    for(auto i=s.lengths.cbegin();i!=s.lengths.cend();++i)frequent.append({i.value(),i.key()});
    std::sort(frequent.rbegin(),frequent.rend());
    for(int i=0;i<qMin(8,frequent.size());i++)out+=QString("%1 B　/　%2<br>").arg(frequent[i].second).arg(digits(frequent[i].first));
    return out;
}
StreamView::StreamView(QWidget *parent):QWidget(parent),model(new EventModel(this)),series(new Series){
    auto layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(8);
    auto tools=new QFrame;tools->setObjectName("toolbar");auto bar=new QHBoxLayout(tools);
    auto title=new QLabel("等时流");title->setObjectName("title");
    choose->setMinimumWidth(296);metric->setMinimumWidth(128);
    bar->addWidget(title);bar->addWidget(choose);bar->addWidget(metric);bar->addWidget(warnings);bar->addWidget(count);bar->addStretch();
    bar->addWidget(profile);bar->addWidget(exportBtn);bar->addWidget(jump);
    layout->addWidget(tools);
    auto body=new QHBoxLayout;layout->addLayout(body,1);
    auto pane=new QFrame;pane->setObjectName("detail");
    auto col=new QVBoxLayout(pane);body->addWidget(pane,1);
    headline->setObjectName("tag");col->addWidget(headline);
    wave->hide();col->addWidget(wave,1);
    wave->locate=[this](u64 n){if(locate)locate(n);};
    stats->setOpenLinks(false);
    connect(stats,&QTextBrowser::anchorClicked,this,[this](const QUrl &url){
        if(complete && locate && url.scheme()=="packet")locate(url.path().toULongLong());
    });
    series->setMinimumHeight(105);series->setMaximumHeight(180);series->setCursor(Qt::PointingHandCursor);
    col->addWidget(series,1);col->addWidget(table,3);
    table->setModel(model);table->setShowGrid(false);table->setAlternatingRowColors(true);
    table->setSelectionMode(QAbstractItemView::SingleSelection);table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->verticalHeader()->hide();table->verticalHeader()->setDefaultSectionSize(28);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    int widths[]={103,126,87,90,90,105,86,310};
    for(int i=0;i<8;i++)table->setColumnWidth(i,widths[i]);
    table->horizontalHeader()->setStretchLastSection(true);
    auto side=new QFrame;side->setObjectName("detail");side->setMinimumWidth(320);side->setMaximumWidth(364);
    auto sideCol=new QVBoxLayout(side);body->addWidget(side);
    auto label=new QLabel("端点统计　·　全归档");label->setObjectName("title");sideCol->addWidget(label);sideCol->addWidget(stats);
    auto hint=new QLabel("时间以分析仪为参考。提示需结合原始包核实，间隔偏长不等于丢帧。双击事件可定位到对应包。");
    hint->setObjectName("hint");layout->addWidget(hint);
    connect(choose,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{updateRows(false);});
    connect(metric,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{updateRows(true);});
    connect(warnings,&QCheckBox::toggled,this,[this]{updateRows(false);});
    connect(table->selectionModel(),&QItemSelectionModel::currentRowChanged,this,[this]{focusEvent();});
    connect(jump,&QPushButton::clicked,this,[this]{
        int n=table->currentIndex().row();
        if(locate && complete && n>=0 && n<model->rows.size())locate(model->rows[n].seq);
    });
    connect(table,&QTableView::doubleClicked,jump,&QPushButton::click);
    series->select=[this](u64 seq){
        u64 delta=UINT64_MAX;int best=-1;
        for(int i=0;i<model->rows.size();++i){
            auto &e=model->rows[i];u64 n=e.seq;
            auto diff=qMax(seq,n)-qMin(seq,n);
            if(diff<delta){delta=diff;best=i;}
        }
        if(best>=0){table->selectRow(best);table->scrollTo(model->index(best,0),QAbstractItemView::PositionAtCenter);}
    };
    connect(exportBtn,&QPushButton::clicked,this,[this]{
        if(!report)return;
        auto path=QFileDialog::getSaveFileName(this,"保存等时分析","streams.json","JSON (*.json)");
        if(path.isEmpty())return;
        QSaveFile file(path);
        auto data=QJsonDocument(report->json()).toJson();
        if(!file.open(QIODevice::WriteOnly) || file.write(data)!=data.size() || !file.commit())
            QMessageBox::warning(this,"导出失败",file.errorString());
    });
    display({},false);
}
const Stream *StreamView::stream()const{
    int i=choose->currentIndex();
    return report && i>=0 && i<report->streams.size()?&report->streams[i]:nullptr;
}
void StreamView::display(Snapshot data,bool finished){
    report=std::move(data);complete=finished;selectedData=0;
    exportBtn->setEnabled(complete && bool(report));profile->setEnabled(complete);
    int n=choose->currentIndex();
    QSignalBlocker block(choose);
    choose->clear();
    if(report)for(auto &s:report->streams)choose->addItem(s.title());
    if(choose->count())choose->setCurrentIndex(qBound(0,n,choose->count()-1));
    updateRows(true);
}
void StreamView::focusEvent(){
    int row=table->currentIndex().row();
    bool valid=row>=0 && row<model->rows.size();
    jump->setEnabled(complete && valid);
    series->marker=valid?model->rows[row].tick:0;
    if(valid)for(const auto &p:qAsConst(series->points))if(p.seq==model->rows[row].seq){series->marker=p.tick;break;}
    series->update();
}
void StreamView::updateRows(bool retain){
    auto s=stream();int n=retain?table->currentIndex().row():0;
    model->load(s,report?report->hz:1,warnings->isChecked());
    choose->setEnabled(bool(s));warnings->setEnabled(bool(s));
    count->setText(QString("%1 条事件").arg(model->rowCount()));
    series->controls.clear();
    QSignalBlocker lock(metric);
    const int selected=retain?metric->currentIndex():0;
    metric->clear();
    QString continuity;
    if(report){
        const auto &t=report->timeline;
        continuity=QString("SOF 间断 %1 次，%2 次与总线事件重叠。采集缺口 %3 次，时钟丢失 %4 次。")
            .arg(t.breaks.size()).arg(t.correlated).arg(report->gaps).arg(report->clockLosses);
        if(t.omitted || t.unmatchedIntervals)continuity+=" 仅显示保留的记录。";
    }
    if(s){
        stats->setHtml(describe(*report,*s)+"<p>"+continuity+"</p>");
        auto video=s->fmt.kind==Kind::Video;
        auto feedback=s->fmt.kind==Kind::Feedback;
        series->hz=report->hz;
        if(video)metric->addItems({"视频帧率","帧间隔","帧大小"});
        else if(s->fmt.kind==Kind::Audio)metric->addItems({"总线采样率","最大间隔偏差","音频波形"});
        else metric->addItem(feedback?"时钟反馈":"服务周期");
        metric->setCurrentIndex(qBound(0,selected,metric->count()-1));
        int mode=metric->currentIndex();
        QString unit=video?QStringList{"FPS","ms","B"}.at(mode):(mode?"μs":"Hz");
        series->unit=metric->currentText()+"   "+unit;
        series->points=s->points;
        if(mode)for(auto &p:series->points){
            if(!video && p.intervalMs<0)p.valid=false;
            p.rate=mode==2?p.size:video?p.intervalMs:p.intervalMs*1000;
        }
        for(auto &e:s->events){
            if(e.code=="AE_PRIORITY" || e.code=="MUTE" || e.code.endsWith("_RATE"))
                series->controls.append({e.tick,e.code=="AE_PRIORITY"?(e.amount?"允许降帧":"固定帧率策略"):label(e.code)});
        }
        QString range;
        double low=1e15,high=0;
        for(auto &p:series->points)if(p.valid){low=qMin(low,p.rate);high=qMax(high,p.rate);}
        if(high>=low)range="    ·    "+decimal(low)+" – "+decimal(high)+" "+unit;
        headline->setText(QString("%1    ·    %2 个服务周期    ·    %3").arg(s->title(),digits(s->services),
            video?digits(s->frames)+" 帧":digits(s->bytes)+" B")+range);
        if(model->rowCount())table->selectRow(qBound(0,n,model->rowCount()-1));
    }else{
        series->points.clear();
        headline->setText("等待已启用的等时端点");
        stats->setPlainText(continuity+"\n\n请从枚举前开始 RAW 采集，再启动视频或音频流。\n\n若只抓到传输中段，可在回放时用“指定端点”加载 JSON 配置。");
    }
    bool audio=s && s->fmt.kind==Kind::Audio;
    bool waveform=audio && metric->currentIndex()==2;
    wave->setVisible(waveform);
    if(waveform){
        wave->showStream(report,choose->currentIndex(),complete);
        if(selectedData){wave->highlight(selectedData);selectedData=0;}
    }
    else wave->showStream(report,-1,complete);
    headline->setVisible(!waveform);series->setVisible(!waveform);table->setVisible(!waveform);
    jump->setVisible(!waveform);warnings->setVisible(!waveform);count->setVisible(!waveform);
    focusEvent();
}
void StreamView::highlight(const Packet &packet){
    if(!complete || !report || !packet.data() || packet.ep==0)return;
    int ep=packet.ep+(packet.token==In?128:0);
    for(int i=0;i<report->streams.size();++i){
        const auto &s=report->streams.at(i);
        if(packet.ep<1 || s.fmt.kind!=Kind::Audio || s.fmt.addr!=packet.addr || s.fmt.endpoint!=ep ||
           packet.seq<s.first || packet.seq>s.last+6)continue;
        if(metric->currentIndex()!=2){selectedData=packet.seq;return;}
        selectedData=0;
        if(choose->currentIndex()!=i){choose->setCurrentIndex(i);metric->setCurrentIndex(2);}
        wave->highlight(packet.seq);return;
    }
    // An orphan DATA after a boundary has no endpoint. Invalidate the
    // previous cursor without choosing a stream based on an unproven token.
    selectedData=0;
    if(metric->currentIndex()==2)wave->highlight(packet.seq);
}
void StreamView::status(QJsonObject &j)const{
    j["streams"]=isVisible();j["streamCount"]=choose->count();j["stream"]=choose->currentIndex()+1;
    j["metric"]=metric->currentIndex()+1;
    j["warnings"]=warnings->isChecked();j["eventCount"]=model->rowCount();
    int n=table->currentIndex().row();j["eventRow"]=n+1;
    if(n>=0 && n<model->rows.size())j["eventSeq"]=QString::number(model->rows[n].seq);
    if(auto s=stream()){
        j["streamKind"]=s->fmt.name();j["streamRate"]=s->rate(report->hz);
        j["videoFrames"]=double(s->frames);j["pcmFrames"]=double(s->samples);
        if(s->fmt.kind==Kind::Audio){
            j["streamBusRate"]=s->nominalRate();
            auto audio=s->audio.summary(s->fmt,report->hz);
            audio["tokens"]=double(s->tokens);audio["data_packets"]=double(s->packets);
            audio["first_token"]=double(s->first);audio["all_zero"]=double(s->allZero);
            audio["missing_slots"]=double(s->missing);audio["without_data"]=double(s->noData);
            audio["invalid"]=double(s->invalid);audio["sliced"]=double(s->sliced);
            j["audio"]=audio;
            j["zlp"]=QJsonObject{{"total",double(s->zlpCount())},{"startup",double(s->startZlp)},
                {"running",double(s->runZlp)},{"unknown",double(s->unknownZlp)}};
            wave->status(j);
        }
    }
}
}
