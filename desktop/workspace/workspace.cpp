#include "view.h"
#include "packets.h"
#include "chartboard.h"

namespace scopeui {
namespace {
using Json=QJsonObject;
using Array=QJsonArray;
QString format(QJsonValue v,int precision=0){
    return v.isDouble()?QString::number(v.toDouble(),'f',precision):QStringLiteral("—");
}
QString dateLabel(Json task){
    static const QMap<QString,QString> names{
        {"archive_open","归档回放"},{"capture_start","硬件采集"},{"capture_compare","多次对比"},
        {"throughput_analyze","有效吞吐"},{"timing_analyze","时间间隔"},{"retry_analyze","重试分析"},
        {"sof_analyze","帧与微帧"},{"hid_analyze","HID 回报"},{"request_analyze","推定请求边界"},
        {"archive_export","文件导出"},{"policy_preview","策略预演"}};
    static const QMap<QString,QString> states{{"done","完成"},{"running","运行中"},{"failed","失败"},{"cancelled","已取消"}};
    auto key=task.value("op").toString();
    auto label=task.value("parameters").toObject().value("label").toString();
    return QDateTime::fromMSecsSinceEpoch(qint64(task.value("created").toDouble())).toString("HH:mm:ss")+
        "   "+names.value(key,key)+"   "+states.value(task.value("status").toString())+"   "+label;
}
QString escape(QJsonValue v){return v.toString().toHtmlEscaped();}
QString clockText(QJsonValue v){return QDateTime::fromMSecsSinceEpoch(qint64(v.toDouble())).toString("MM-dd HH:mm:ss");}
void choose(QComboBox *box,QString id){
    auto i=box->findData(id);
    if(i>=0 && box->currentIndex()!=i)box->setCurrentIndex(i);
}
void populate(QComboBox *box,QVector<QPair<QString,QString>> rows){
    QSignalBlocker guard(box);
    QString old=box->currentData().toString();
    if(box->count()!=rows.size())box->clear();
    for(int i=0;i<rows.size();++i){
        auto row=rows.at(i);
        if(i>=box->count())box->addItem(row.second,row.first);
        else{box->setItemText(i,row.second);box->setItemData(i,row.first);}
    }
    if(!old.isEmpty())choose(box,old);
}
QVector<Json> sorted(Json items){
    QVector<Json> v;
    for(auto item:items)v.append(item.toObject());
    std::sort(v.begin(),v.end(),[](Json a,Json b){return a["created"].toDouble()>b["created"].toDouble();});
    return v;
}
QString resultTable(Array rows){
    QString h="<h3>引擎实测  ·  点击范围核对原始包</h3><table width='100%' cellpadding='5' cellspacing='1' bgcolor='#dfe9f4'><tr bgcolor='#edf4fc'>";
    for(QString title:{"样本","MiB/s","OUT NAK","重试","重试 %","STALL","帧利用 %","P95 µs","回报 Hz","包号"})h+="<th>"+title+"</th>";
    h+="</tr>";
    for(int i=0;i<rows.size();++i){
        Json r=rows.at(i).toObject();
        auto percent=[](QJsonValue v){return v.isDouble()?format(v.toDouble()*100,2):QString("—");};
        auto label=r["parameters"].toObject()["label"].toString(r["archive_id"].toString().left(8));
        auto link=QString("<a href='range:%1'>%2 – %3</a>").arg(i).arg(format(r["first"]),format(r["last"]));
        h+="<tr bgcolor='white'>";
        for(auto cell:{label.toHtmlEscaped(),format(r["mib_s"],3),format(r["out_nak"]),format(r["retries"]),
                percent(r["retry_ratio"]),format(r["stalls"]),percent(r["sof"].toObject()["utilization"]),
                format(r["interval"].toObject()["p95_us"],2),format(r["report_hz"],1),link})h+="<td>"+cell+"</td>";
        h+="</tr>";
    }
    h+="</table>";
    for(auto row:rows)for(auto w:row.toObject()["warnings"].toArray())h+="<p style='color:#b54a29'>"+escape(w)+"</p>";
    return h;
}
}
class Chart final:public QWidget {
public:
    Json info;
    Chart(){setMinimumHeight(88);setMaximumHeight(104);}
    void paintEvent(QPaintEvent *)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);p.fillRect(rect(),Qt::white);
        auto trace=info["trace"].toArray(),comparisons=info["comparisons"].toArray();
        bool compare=!comparisons.isEmpty();
        if(compare)trace=comparisons;
        if(trace.isEmpty() && info.contains("mib_s"))trace.append(info);
        double peak=0;
        for(auto v:trace)peak=qMax(peak,v.toObject()["mib_s"].toDouble());
        p.setPen(QColor("#264770"));
        auto title=compare?"各组有效吞吐":info.contains("trace")?"DATA 流量（含重传）":"有效吞吐";
        p.drawText(12,21,QString("%1   ·   %2 MiB/s").arg(title,trace.isEmpty()?"—":format(peak,2)));
        int w=width()*45/100;
        double step=(w-24.)/qMax(1,trace.size());
        for(int i=0;i<trace.size();++i){
            auto row=trace.at(i).toObject();
            auto x=12+i*step,h=(height()-38)*row["mib_s"].toDouble()/qMax(peak,.001);
            p.fillRect(QRectF(x,height()-9-h,qMax(1.,step-2),h),QColor(i%2 && compare?"#366fbe":"#009b91"));
            if(row["fault"].toBool() || row["trigger"].toBool()){
                p.setPen(QPen(QColor(row["fault"].toBool()?"#d53f45":"#f49931"),2));
                p.drawLine(int(x),27,int(x),height()-7);
            }
        }
        auto pids=info["pids"].toObject();
        if(compare || info.contains("mib_s")){
            auto j=trace.first().toObject();
            auto sof=j["sof"].toObject();
            p.setPen(QColor("#264770"));
            p.drawText(w,22,"首组  ·  有效帧 "+format(sof["valid_frames"])+"    总线空闲 "+format(sof["bus_idle"]));
            p.drawText(w,47,"目标无成功 "+format(sof["without_success"])+"    最长连续 "+format(sof["max_without_success_run"]));
            p.drawText(w,72,"有效字节 "+format(j["payload_bytes"])+"    成功包 "+format(j["success_packets"]));
            return;
        }
        auto counts=[&](QString name){return info.isEmpty()?QString("—"):format(pids.value(name).toDouble());};
        int left=w;
        for(auto pid:QStringList{"ACK","NAK","STALL","NYET","SOF"}){
            p.setPen(QColor("#56728b"));p.drawText(left,21,pid);
            p.setPen(QColor("#193958"));p.drawText(left,43,counts(pid));left+=width()/10;
        }
        auto ep=info["observed"].toObject();
        QStringList lines;
        for(auto i=ep.begin();i!=ep.end();++i)lines<<QString("%1   %2 KiB").arg(i.key(),format(i.value().toDouble()/1024,1));
        auto line=lines.isEmpty()?QString("触发包  %1    ·    错误  %2").arg(format(info["trigger_seq"]),format(info["errors"])):lines.join("     ");
        p.drawText(w,71,fontMetrics().elidedText(line,Qt::ElideRight,width()-w-10));
    }
};
Workspace::Workspace(){
    packets=new EvidencePackets;
    chart=new Chart;
    board=new ChartBoard;
    board->locate=[this](Json ref){locate(ref);};
    charts->setCheckable(true);
    connect(charts,&QPushButton::clicked,this,[this](bool enabled){showCharts(enabled);});
    auto layout=new QVBoxLayout(this);
    auto top=new QHBoxLayout;
    layout->addLayout(top);
    instrument->setObjectName("title");instrument->setTextFormat(Qt::PlainText);
    instrument->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    top->addWidget(instrument,1);top->addWidget(charts);top->addWidget(follow);top->addWidget(stop);top->addWidget(manual);
    stop->setObjectName("stop");jump->setObjectName("go");
    layout->addWidget(chart);
    layout->addWidget(stack,1);
    auto footer=new QHBoxLayout;
    layout->addLayout(footer);
    footer->addWidget(snapshotError);footer->addWidget(message,1);
    snapshotError->setTextFormat(Qt::PlainText);
    snapshotError->hide();
    message->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    auto home=new QWidget;stack->addWidget(home);stack->addWidget(packets);stack->addWidget(board);
    auto column=new QVBoxLayout(home);column->setContentsMargins(0,0,0,0);
    auto bar=new QHBoxLayout;
    bar->addWidget(new QLabel("调试会话"));bar->addWidget(sessions,2);
    bar->addWidget(new QLabel("任务"));bar->addWidget(tasks,3);
    bar->addWidget(progress,1);bar->addWidget(original);column->addLayout(bar);
    for(auto box:{sessions,tasks,evidence})box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto split=new QSplitter;
    auto tabs=new QTabWidget;
    tabs->addTab(notes,"任务");tabs->addTab(parameters,"配置与结果");tabs->addTab(operations,"操作记录");
    parameters->setReadOnly(true);
    operations->setReadOnly(true);operations->setLineWrapMode(QPlainTextEdit::NoWrap);
    split->addWidget(tabs);
    auto right=new QWidget;
    auto panel=new QVBoxLayout(right);panel->setContentsMargins(4,0,0,0);
    auto links=new QHBoxLayout;
    links->addWidget(new QLabel("会话结论"));links->addWidget(evidence,1);links->addWidget(jump);
    panel->addLayout(links);panel->addWidget(analysis,1);analysis->setOpenLinks(false);
    split->addWidget(right);split->setSizes({270,870});column->addWidget(split,1);
    connect(sessions,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{refresh();});
    for(auto box:{tasks,evidence})connect(box,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{showResult();});
    connect(follow,&QCheckBox::toggled,this,[this](bool enabled){if(enabled)followFocus();});
    connect(stop,&QPushButton::clicked,this,[this]{command("manual_stop");});
    connect(manual,&QPushButton::clicked,this,[this]{command(state.manual?"manual_release":"manual_takeover");});
    connect(jump,&QPushButton::clicked,this,[this]{locate(evidence->currentData(Qt::UserRole+1).toJsonObject());});
    connect(original,&QPushButton::clicked,this,[this]{
        auto row=original->property("target").toJsonObject();
        locate({{"archive_id",row["archive_id"]},{"seq",row["first"]}});
    });
    connect(analysis,&QTextBrowser::anchorClicked,this,[this](QUrl url){
        auto row=analysis->property("ranges").toJsonArray().at(url.path().toInt()).toObject();
        locate({{"archive_id",row["archive_id"]},{"seq",row["first"]}});
    });
    connect(packets->back,&QPushButton::clicked,this,[this]{
        stack->setCurrentIndex(charts->isChecked()?2:0);
    });
    auto timer=new QTimer(this);
    connect(timer,&QTimer::timeout,this,[this]{if(isVisible())reload();});
    timer->start(285);
    reload();
}
QPushButton *Workspace::back()const{return packets->back;}
void Workspace::showCharts(bool enabled,bool published){
    if(enabled){
        auto id=sessions->currentData().toString();
        if(id.isEmpty())for(int i=1;i<sessions->count();++i){
            id=sessions->itemData(i).toString();
            if(reader.hasCharts(id)){choose(sessions,id);break;}
        }
        try{board->load(reader.charts(id,published));}
        catch(const Failure &e){message->setText(e.text);enabled=false;}
    }
    charts->setChecked(enabled);
    charts->setText(enabled?"任务与证据":"会话图表");
    chart->setVisible(!enabled);
    stack->setCurrentIndex(enabled?2:0);
    showResult();
}
void Workspace::locate(Json ref){
    auto info=state.archives[ref["archive_id"].toString()].toObject();
    if(info.isEmpty()){message->setText("找不到来源归档，无法定位");return;}
    packets->open(info,u64(ref["seq"].toDouble()),u64(ref["last"].toDouble()));
    stack->setCurrentWidget(packets);
}
void Workspace::refresh(){
    auto session=sessions->currentData().toString();
    auto record=state.sessions[session].toObject();
    QString html="<h3>"+(session.isEmpty()?QString("历史任务"):escape(record["goal"]))+"</h3>";
    for(QString k:{"device","firmware","hardware","host","conditions","step","status","progress","report"})
        if(record.contains(k))html+="<p><b>"+k+"</b>  "+record[k].toVariant().toString().toHtmlEscaped()+"</p>";
    for(auto step:record["steps"].toArray())html+="<p>• "+escape(step)+"</p>";
    QVector<QPair<QString,QString>> rows;
    for(auto task:sorted(state.tasks)){
        if(!session.isEmpty() && task["session_id"]!=session)continue;
        auto tag=dateLabel(task);
        rows.append({task["task_id"].toString(),tag});
        html+="<p>"+tag.toHtmlEscaped()+"</p>";
    }
    populate(tasks,rows);
    notes->setHtml(html);
    rows.clear();
    QVector<Json> proofs;
    for(auto j:sorted(state.sessions)){
        if(!session.isEmpty() && j["session_id"]!=session)continue;
        auto list=j["evidence"].toArray();
        for(int i=list.size()-1;i>=0;--i){
            auto e=list.at(i).toObject();
            proofs.append(e);
            rows.append({e["evidence_id"].toString(),"#"+format(e["seq"])+"  "+e["conclusion"].toString()});
        }
    }
    populate(evidence,rows);
    for(int i=0;i<proofs.size();++i)evidence->setItemData(i,proofs[i],Qt::UserRole+1);
    showResult();
}
void Workspace::showResult(){
    const auto task=state.tasks.value(tasks->currentData().toString()).toObject();
    const Json j=task["summary"].toObject();
    auto target=j;
    if(!j.value("comparisons").toArray().isEmpty())target=j.value("comparisons").toArray().first().toObject();
    else target["archive_id"]=task.value("archive_id");
    original->setEnabled(state.archives.contains(target.value("archive_id").toString()));
    original->setProperty("target",target);
    progress->setValue(task["progress"].toInt());
    auto active=state.tasks.value(state.active).toObject();
    auto live=active.isEmpty()?task:active;
    auto cfg=live["parameters"].toObject();
    auto counters=live["live"].toObject();
    if(counters.isEmpty())counters=j;
    chart->info=counters;chart->update();
    if(active.isEmpty() && !counters.contains("packets")){
        auto aid=task["archive_id"].toString();
        if(!aid.isEmpty())counters=state.archives[aid].toObject();
    }
    auto speed=cfg.value("speed").toString(counters["speed"].toString());
    auto title=QString("%1   ·   %2   %3   %4    %5 ms    %6 包    丢失 %7    触发 #%8")
        .arg(state.connections.isEmpty()?"未选择仪器":"已选择仪器",
             active.isEmpty()?"空闲":"采集中",speed,cfg["mode"].toString(),format(counters["elapsed_ms"]),
             format(counters["packets"]),format(counters["lost"]),format(counters["trigger_seq"]));
    if(active.isEmpty() && j.contains("comparisons"))
        title=QString("历史对比    ·    %1 组采集    ·    实测范围见下表").arg(j["comparisons"].toArray().size());
    if(task.isEmpty() && active.isEmpty())title="暂无任务    ·    等待 Analyzer MCP";
    if(charts->isChecked() && active.isEmpty())title="会话图表    ·    "+sessions->currentText();
    instrument->setText(title);
    instrument->setToolTip((title+"\n"+QString::fromUtf8(QJsonDocument(cfg).toJson())).toHtmlEscaped());
    QString html;
    auto displayed=task;
    if(!task.isEmpty() && !task.contains("analysis_version"))displayed["analysis_version"]="历史版本未知";
    if(!active.isEmpty()){
        displayed["生效配置"]=cfg;
        html+="<b>当前采集　"+escape(cfg["mode"])+"　"+escape(cfg["speed"])+"　"+
            format(cfg["duration_ms"])+" ms　"+escape(active["client"])+"</b><p>生效策略见左侧“配置与结果”。</p>";
    }
    auto old=parameters->verticalScrollBar()->value();
    parameters->setPlainText(QString::fromUtf8(QJsonDocument(displayed).toJson()));
    parameters->verticalScrollBar()->setValue(old);
    auto rows=j["comparisons"].toArray();
    if(j.contains("available"))rows.append(j);
    if(!rows.isEmpty())html+=resultTable(rows);
    if(rows.isEmpty()){
        for(auto w:j["warnings"].toArray())html+="<p style='color:#b54a29'>"+escape(w)+"</p>";
        if(j.contains("packets")){
            html+="<h3>原始归档</h3><p>"+escape(j["path"])+"</p><p>"+format(j["packets"])+
                " 包　缺口 "+format(j["gaps"])+"　截短 "+format(j["sliced"])+"　过滤 "+format(j["filtered"])+"</p>";
        }
    }
    if(task.contains("error"))html+="<p style='color:#b43c40'>"+escape(task["error"])+"</p>";
    const auto e=evidence->currentData(Qt::UserRole+1).toJsonObject();
    jump->setEnabled(!e.isEmpty());
    if(!e.isEmpty()){
        html+="<h3>AI 提交  ·  "+escape(e["conclusion"])+"</h3>";
        const double first=e["tick"].toDouble(),last=e["last_tick"].toDouble(first);
        if(e["start_tick"].toDouble()>qMin(first,last) || e["end_tick"].toDouble(qMax(first,last))<qMax(first,last))
            html+="<p style='color:#b43c40'>历史证据的时间窗与原始包不一致</p>";
        for(auto kv:QStringList{"problem 问题","conditions 条件","expected 预期","actual 实际","basis 依据","comparison 对比","hypothesis 尚未验证的推测"}){
            auto key=kv.section(' ',0,0);
            if(e.contains(key))html+="<p><b>"+kv.section(' ',1)+"</b>　"+escape(e[key])+"</p>";
        }
        html+="<p>证据  "+escape(e["archive_id"])+"  #"+format(e["seq"])+"  tick "+format(e["tick"])+"</p>";
    }
    if(task.isEmpty())html+="<h3>等待分析任务</h3><p>通过 Analyzer MCP 创建会话并打开归档。开启跟随后，工作台会显示 AI 当前关注的证据。</p>";
    else{
        const auto measured=rows;
        for(auto row:measured){
            auto metric=row.toObject();
            QString name=metric["parameters"].toObject()["label"].toString(metric["archive_id"].toString().left(8));
            html+="<h3>"+name.toHtmlEscaped()+"　·　时间与证据</h3>";
            for(auto kv:QStringList{"interval 事件间隔","retry_wait 重试等待","request_wait 推定请求等待","report_interval 回报间隔"}){
                auto interval=metric[kv.section(' ',0,0)].toObject();
                if(interval.isEmpty())continue;
                auto at=interval["max_at"].toObject();
                html+="<p>"+kv.section(' ',1)+"　P50 "+format(interval["p50_us"],2)+" µs　P99 "+
                    format(interval["p99_us"],2)+" µs　最大 "+format(interval["max_us"],2)+
                    " µs　<a href='range:"+QString::number(rows.size())+"'>#"+format(at["first"])+" – #"+format(at["last"])+"</a></p>";
                at["archive_id"]=metric["archive_id"];
                rows.append(at);
            }
        }
        html+="<p style='color:#607690'>详细参数与引擎结果见左侧“配置与结果”。</p>";
    }
    analysis->setProperty("ranges",rows);
    auto scroll=analysis->verticalScrollBar()->value();
    analysis->setHtml(html);analysis->verticalScrollBar()->setValue(scroll);
}
void Workspace::followFocus(){
    const auto f=state.focus;
    revision=f["revision"].toString();
    const auto info=state.archives[f["archive_id"].toString()].toObject();
    const auto proof=f["evidence_id"].toString();
    auto task=f.value("task_id").toString();
    if(task.isEmpty() && proof.isEmpty())task=info["task_id"].toString();
    const auto job=state.tasks[task].toObject();
    choose(sessions,f.value("session_id").toString(job["session_id"].toString()));
    bool showing=f["op"]=="view_show_charts";
    showCharts(showing,showing);
    if(showing)return;
    if(!task.isEmpty())choose(tasks,task);
    if(!proof.isEmpty())choose(evidence,proof);
    if(!proof.isEmpty() || f["op"]=="view_locate" || f["op"]=="view_highlight" || f["op"]=="view_show_capture"){
        locate(f);
        return;
    }
    // A task can carry an archive and a first packet even for a results view.
    packets->reset();
    stack->setCurrentIndex(0);
    if(!task.isEmpty()){
        int match=-1;
        for(int i=0;i<evidence->count();++i){
            const auto e=evidence->itemData(i,Qt::UserRole+1).toJsonObject();
            if(e["task_id"]==task){match=i;break;}
            if(match<0 && !e.contains("task_id") && e["archive_id"]==job["archive_id"])match=i;
        }
        evidence->setCurrentIndex(match);
    }
    analysis->verticalScrollBar()->setValue(0);
}
void Workspace::command(QString op){
    try{
        port.send(op,state.active);
        message->setText("等待引擎确认…");
    }catch(const Failure &e){message->setText(e.text);}
}
void Workspace::showEvent(QShowEvent *e){
    QWidget::showEvent(e);
    reload();
    if(stack->currentWidget()==board && !follow->isChecked())showCharts(true);
}
void Workspace::reload(){
    try{
        const auto response=port.takeReceipt();
        if(!response.isEmpty())message->setText(response);
        readWorkspace();
        if(follow->isChecked() && isVisible() && !window()->isMinimized())
            port.serveScreenshot([this]{return grab();});
    }catch(const Failure &e){message->setText(e.text);}
}
void Workspace::readWorkspace(){
    using Change=WorkspaceReader::Change;
    Change change;
    try{change=reader.refresh();}
    catch(const Failure &e){
        snapshotError->setText(e.text);
        snapshotError->show();
        return;
    }
    if(change==Change::Unavailable){
        instrument->setText("等待 Analyzer Engine");stop->setEnabled(false);manual->setEnabled(false);
        manual->setText("人工接管");refresh();return;
    }
    // Only a successful snapshot read resolves this error. Keep operator notices intact.
    if(!snapshotError->text().isEmpty()){
        snapshotError->clear();
        snapshotError->hide();
    }
    manual->setEnabled(port.online());
    if(change==Change::Unchanged)return;
    if(change==Change::History){
        QVector<QPair<QString,QString>> rows{{"","全部会话"}};
        for(auto j:sorted(state.sessions))
            rows.append({j["session_id"].toString(),j["goal"].toString()});
        populate(sessions,rows);
    }
    stop->setEnabled(!state.active.isEmpty());
    manual->setText(state.manual?"释放接管":"人工接管");
    QStringList lines;
    for(auto v:state.log){
        auto l=v.toObject();
        lines.prepend(clockText(l["time"])+"  "+l["op"].toString()+"  "+l["client"].toString());
    }
    operations->setPlainText(lines.join("\n"));
    if(change==Change::History)refresh();else showResult();
    if(follow->isChecked() && state.focus["revision"]!=revision)followFocus();
}
Json Workspace::describe()const{
    auto j=packets->state();
    j["aiPackets"]=stack->currentIndex()==1;
    j["aiCharts"]=stack->currentIndex()==2;
    if(charts->isChecked()){
        const auto detail=board->state();
        for(auto i=detail.begin();i!=detail.end();++i)j[i.key()]=i.value();
    }
    j["aiFollow"]=follow->isChecked();
    j["aiSession"]=sessions->currentData().toString();
    j["aiTask"]=tasks->currentData().toString();
    j["aiEvidence"]=evidence->currentData().toString();
    j["aiEvidenceCount"]=evidence->count();
    j["aiActive"]=state.active;
    j["aiManual"]=state.manual;
    j["aiWorkspaceError"]=snapshotError->text();
    j["aiMessage"]=message->text();
    return j;
}
}
