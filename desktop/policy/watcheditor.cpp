#include "watcheditor.h"

namespace scopeui {
namespace {
void observeFields(QWidget *section,std::function<void()> notify,QComboBox *ignore=nullptr){
    for(auto box:section->findChildren<QSpinBox*>())
        QObject::connect(box,qOverload<int>(&QSpinBox::valueChanged),section,notify);
    for(auto box:section->findChildren<QComboBox*>())if(box!=ignore)
        QObject::connect(box,qOverload<int>(&QComboBox::currentIndexChanged),section,notify);
    for(auto box:section->findChildren<QCheckBox*>())QObject::connect(box,&QCheckBox::toggled,section,notify);
    for(auto field:section->findChildren<QLineEdit*>())QObject::connect(field,&QLineEdit::textEdited,section,notify);
}
QStringList names(){
    static const QStringList ids=[]{
        QFile f(":/ui/events.json");
        uba::require(f.open(QIODevice::ReadOnly),"无法读取事件目录");
        QStringList result;
        for(auto id:QJsonDocument::fromJson(f.readAll()).array())result<<id.toString();
        return result;
    }();
    return ids;
}
const QStringList keys={"mark","trigger","pulse"};
QSpinBox *spin(int low,int high,QString special={}){
    auto w=new QSpinBox;
    w->setRange(low,high);w->setSpecialValueText(special);
    w->setMinimumWidth(high>100000?119:76);
    return w;
}
QLineEdit *number(bool hex=false){
    auto w=new QLineEdit;
    w->setValidator(new QRegularExpressionValidator(QRegularExpression(hex?"[0-9A-Fa-f]{1,8}":"[0-9]{1,10}"),w));
    w->setMinimumWidth(108);w->setMaximumWidth(138);
    w->setToolTip(hex?"十六进制小端整数，最多 8 位，不含 0x":"60 MHz 时钟拍数，1 ms = 60000 拍");
    return w;
}
double readNumber(QLineEdit *field,int base=10){
    bool ok=false;
    auto v=field->text().toUInt(&ok,base);
    uba::require(ok,base==16?"请填写 1 到 8 位十六进制数":"请填写 0 至 4294967295 的整数");
    return v;
}
QString digits(QJsonValue x,int base=10,int fallback=0){
    return QString::number(quint32(x.toDouble(fallback)),base).toUpper();
}
void put(QJsonObject &o,QString k,int value,int fallback){
    if(value!=fallback)o[k]=value;
    else o.remove(k);
}
QHBoxLayout *row(QVBoxLayout *v){
    auto r=new QHBoxLayout;v->addLayout(r);r->setSpacing(8);return r;
}
void field(QHBoxLayout *r,QString title,QWidget *w){
    r->addWidget(new QLabel(title));r->addWidget(w);
}
}
QString WatchEditor::eventLabel(int code){
    static const QStringList labels=[]{
        QFile f(":/ui/event_labels.json");
        uba::require(f.open(QIODevice::ReadOnly),"无法读取事件名称");
        QStringList result;
        for(auto label:QJsonDocument::fromJson(f.readAll()).array())result<<label.toString();
        return result;
    }();
    return labels.value(code,names().value(code));
}
WatchEditor::WatchEditor(){
    setObjectName("detail");
    auto v=new QVBoxLayout(this);v->setContentsMargins(10,6,10,8);
    auto head=row(v);
    field(head,"事件序列",stage);head->addWidget(add);head->addWidget(drop);
    error->setStyleSheet("color:#aa3928");head->addWidget(error,1);
    v->addWidget(tabs);
    auto page=[&](QString title){
        auto frame=new QWidget;tabs->addTab(frame,title);
        return new QVBoxLayout(frame);
    };
    auto basic=page("匹配条件");
    auto a=row(basic);
    auto ids=names();
    for(int i=1;i<ids.size();i++)eventBox->addItem(eventLabel(i),ids[i]);
    dir->addItems({"any","in","out","setup","ping"});
    field(a,"事件",eventBox);field(a,"方向",dir);field(a,"地址",address=spin(-1,127,"全部"));
    field(a,"端点",endpoint=spin(-1,15,"全部"));field(a,"PID 低四位",pid=spin(-1,15,"全部"));
    a->addStretch();
    auto b=row(basic);
    field(b,"载荷最小 B",low=spin(0,1024));field(b,"最大 B",high=spin(0,1024));
    field(b,"次数",times=spin(1,65535));b->addWidget(consecutive);b->addStretch();
    auto mask=page("载荷掩码");
    combine->addItems({"AND","OR"});
    for(int i=0;i<2;++i){
        auto r=row(mask);auto &w=probe[i];
        r->addWidget(w.enabled=new QCheckBox(i?"窗口 B":"窗口 A"));
        field(r,"偏移 B",w.offset=spin(0,1023));field(r,"掩码 HEX",w.mask=number(true));
        field(r,"值 HEX",w.value=number(true));r->addWidget(w.invert=new QCheckBox("NOT"));
        if(!i)field(r,"组合",combine);
        r->addStretch();
    }
    auto timing=page("时间与动作");
    const QStringList act={"标记","触发","脉冲"};
    for(int i=0;i<2;++i){
        auto r=row(timing);
        if(!i){
            field(r,"最小间隔",interval=number());field(r,"最大间隔",limit=number());
            field(r,"命中转至",next=spin(0,4,"默认"));
        }else{
            field(r,"时限",wait=number());field(r,"超时转至",fallback=spin(1,4));
        }
        for(int j=0;j<3;++j)r->addWidget(actions[i][j]=new QCheckBox(act[j]));
        r->addStretch();
    }
    connect(stage,QOverload<int>::of(&QComboBox::activated),this,[this](int index){
        try{saveStep();selectStep(index);}catch(const uba::Failure &e){stage->setCurrentIndex(current);fail(e.text);}
    });
    connect(add,&QPushButton::clicked,this,[this]{
        try{
            saveStep();
            steps.append(QJsonObject{{"event","packet"}});
            selectStep(steps.size()-1);tabs->setCurrentIndex(0);
        }catch(const uba::Failure &e){fail(e.text);}
    });
    connect(drop,&QPushButton::clicked,this,[this]{
        try{
            if(current!=steps.size()-1)saveStep();
            steps.removeLast();selectStep(qMin(current,steps.size()-1));
        }catch(const uba::Failure &e){fail(e.text);}
    });
    auto notify=[this]{if(!selecting && changed)changed();};
    observeFields(this,notify,stage);
    for(auto button:{add,drop})connect(button,&QPushButton::clicked,this,notify);
}
void WatchEditor::fail(const QString &msg){error->setText(msg);error->setToolTip(msg);}
void WatchEditor::begin(QJsonArray value){
    steps=std::move(value);
    selectStep(steps.isEmpty()?-1:0);tabs->setCurrentIndex(0);
}
QJsonArray WatchEditor::sequence(){
    saveStep();return steps;
}
void WatchEditor::selectStep(int index){
    QScopedValueRollback<bool> guard(selecting,true);
    fail({});current=index;stage->clear();
    for(int i=0;i<steps.size();++i)stage->addItem(QString("S%1").arg(i+1));
    stage->setCurrentIndex(index);add->setEnabled(steps.size()<4);drop->setEnabled(index>=0);
    for(int i=0;i<3;++i)tabs->setTabEnabled(i,index>=0);
    if(index<0)return;
    auto s=steps.at(index).toObject();
    eventBox->setCurrentIndex(eventBox->findData(s["event"].toString()));
    dir->setCurrentText(s["direction"].toString("any"));address->setValue(s["address"].toInt(-1));
    endpoint->setValue(s["endpoint"].toInt(-1));pid->setValue(s["pid"].toInt(-1));
    low->setValue(s["min_payload"].toInt());high->setValue(s["max_payload"].toInt(1024));
    times->setValue(s["times"].toInt(1));consecutive->setChecked(s["consecutive"].toBool());
    next->setValue(s["next"].toInt());fallback->setValue(s["timeout_next"].toInt(1));
    interval->setText(digits(s["min_ticks"]));limit->setText(digits(s["max_ticks"]));
    wait->setText(digits(s["timeout_ticks"]));
    for(int i=0;i<2;++i){
        const auto item=s.value(i?"on_timeout":"actions");
        for(int j=0;j<3;++j)actions[i][j]->setChecked(item.isUndefined()?
             !i && current==steps.size()-1 && j==1:item.toArray().contains(keys[j]));
        auto p=s["windows"].toArray().at(i).toObject();auto &w=probe[i];
        w.enabled->setChecked(!p.isEmpty());w.invert->setChecked(p["not"].toBool());
        w.offset->setValue(p["offset"].toInt());w.mask->setText(digits(p["mask"],16,255));
        w.value->setText(digits(p["value"],16));
    }
    combine->setCurrentIndex(s["combine"]=="any");
}
void WatchEditor::saveStep(){
    if(current<0)return;
    QJsonObject s{{"event",eventBox->currentData().toString()}};
    if(dir->currentIndex())s["direction"]=dir->currentText();
    put(s,"address",address->value(),-1);put(s,"endpoint",endpoint->value(),-1);put(s,"pid",pid->value(),-1);
    put(s,"min_payload",low->value(),0);put(s,"max_payload",high->value(),1024);
    put(s,"times",times->value(),1);if(consecutive->isChecked())s["consecutive"]=true;
    put(s,"next",next->value(),0);put(s,"timeout_next",fallback->value(),1);
    auto ticks=[&](QString k,QLineEdit *f){auto n=readNumber(f);if(n)s[k]=n;};
    ticks("min_ticks",interval);ticks("max_ticks",limit);ticks("timeout_ticks",wait);
    QJsonArray windows;
    for(int i=0;i<2;++i){
        QJsonArray a;
        for(int j=0;j<3;++j)if(actions[i][j]->isChecked())a.append(keys[j]);
        if(i){if(!a.isEmpty())s["on_timeout"]=a;}
        else if(a!=(current==steps.size()-1?QJsonArray{"trigger"}:QJsonArray{}))s["actions"]=a;
        auto &w=probe[i];if(!w.enabled->isChecked())continue;
        QJsonObject p{{"mask",readNumber(w.mask,16)},{"value",readNumber(w.value,16)}};
        put(p,"offset",w.offset->value(),0);if(w.invert->isChecked())p["not"]=true;
        windows.append(p);
    }
    if(!windows.isEmpty())s["windows"]=windows;
    if(combine->currentIndex())s["combine"]="any";
    steps[current]=s;
}
WindowEditor::WindowEditor(){
    auto common=new QVBoxLayout(this);
    common->setSpacing(14);
    common->addWidget(new QLabel("触发时间与统计   ·   流式采集不保留预触发窗口，统计和预触发窗口不可同时启用。"));
    auto r=row(common);
    field(r,"预触发 ms",pre=spin(-1,43200000,"流式"));field(r,"触发后 ms",post=spin(-1,43200000,"至结束"));
    field(r,"统计周期 ms",period=spin(0,43200000,"关闭"));r->addWidget(only);r->addStretch();
    input->addItems({"off","rising","falling"});output->addItems({"off","high","low"});
    common->addWidget(new QLabel("外部信号"));
    auto pins=row(common);
    field(pins,"T19 输入",input);field(pins,"J15 输出",output);field(pins,"脉宽 ticks",width=number());
    pins->addWidget(new QLabel("3.3 V 逻辑    ·    60,000 ticks = 1 ms"));pins->addStretch();
    auto tracking=common;
    auto line=row(tracking);
    line->addWidget(monitor);pipeDir->addItems({"in","out"});
    field(line,"地址",pipeAddr=spin(1,127));field(line,"端点",pipeEp=spin(1,15));field(line,"方向",pipeDir);
    field(line,"周期 × 125 μs",stride=spin(0,1023,"非周期"));stride->setToolTip("FS 每帧为 8 个单位，1 ms 周期填 8");line->addStretch();
    tracking->addWidget(new QLabel("需启用统计周期。非周期适用于已确认的 Bulk / 中断端点。周期模式按相邻 DATA 间隔估算缺期，1 微帧 = 125 μs。"));
    common->addStretch();
    observeFields(this,[this]{if(changed)changed();});
}
void WindowEditor::enableTiming(bool on,bool defaults){
    pre->setEnabled(on);post->setEnabled(on);
    if(defaults && newTrigger){
        if(!period->value())pre->setValue(uba::policy::Draft::SetupPreMs);
        post->setValue(uba::policy::Draft::SetupPostMs);
    }
    if(on)newTrigger=false;
}
void WindowEditor::begin(const uba::policy::Draft &d){
    newTrigger=d.source==uba::policy::Source::None;
    const auto &source=d.options;
    pre->setValue(d.pre);post->setValue(d.post);
    period->setValue(source["stats_ms"].toInt());only->setChecked(source["stats_only"].toBool());
    const auto m=source.value("monitor").toObject();
    monitor->setChecked(!m.isEmpty());pipeAddr->setValue(m.value("address").toInt(1));
    pipeEp->setValue(m.value("endpoint").toInt(1));pipeDir->setCurrentText(m.value("direction").toString("in"));
    stride->setValue(m.value("period_uf").toInt());
    auto g=source["gpio"].toObject();
    input->setCurrentText(g["input"].toString("off"));output->setCurrentText(g["output"].toString("off"));
    width->setText(digits(g["width_ticks"],10,60));

}
void WindowEditor::write(uba::policy::Draft &d)const{
    auto &draft=d.options;
    d.pre=pre->value();d.post=post->value();
    put(draft,"stats_ms",period->value(),0);
    if(only->isChecked())draft["stats_only"]=true;else draft.remove("stats_only");
    if(monitor->isChecked()){
        draft["monitor"]=QJsonObject{{"address",pipeAddr->value()},{"endpoint",pipeEp->value()},
            {"direction",pipeDir->currentText()},{"period_uf",stride->value()}};
    }else draft.remove("monitor");
    auto n=readNumber(width);
    if(input->currentIndex() || output->currentIndex() || n!=60)
        draft["gpio"]=QJsonObject{{"input",input->currentText()},{"output",output->currentText()},{"width_ticks",n}};
    else draft.remove("gpio");
}
}
