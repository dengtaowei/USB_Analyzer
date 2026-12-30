#include "policyeditor.h"

namespace scopeui {
using namespace uba;
using namespace uba::policy;
PolicyEditor::PolicyEditor(){
    setObjectName("detail");
    auto body=new QVBoxLayout(this);
    body->setContentsMargins(16,10,16,10);body->setSpacing(8);
    auto nav=new QHBoxLayout;
    body->addLayout(nav);body->addWidget(pages,1);
    for(QString title:{"数据过滤","触发条件","采集窗口","策略管理"}){
        auto button=new QPushButton(title);
        button->setCheckable(true);
        int i=navigation->buttons().size();
        navigation->addButton(button,i);nav->addWidget(button);
        connect(button,&QPushButton::clicked,this,[this,i]{go(i);});
    }
    nav->addStretch();nav->addWidget(new QLabel("载入预设"));nav->addWidget(presets);
    QFile catalog(":/ui/presets.json");
    require(catalog.open(QIODevice::ReadOnly),"无法加载硬件预设");
    for(auto item:QJsonDocument::fromJson(catalog.readAll()).array()){
        const auto entry=item.toObject();
        auto text=compact(entry["policy"].toObject());
        presetBanks.insert(compile(text,false).registers(),presets->count());
        presets->addItem(entry["label"].toString(),text);
        presets->setItemData(presets->count()-1,entry["id"].toString(),Qt::UserRole+1);
    }
    require(presets->count(),"硬件预设为空");
    presets->addItem("自定义策略");
    auto trigger=new QWidget;
    auto layout=new QVBoxLayout(trigger);
    layout->setContentsMargins(0,4,0,0);
    auto row=new QHBoxLayout;
    row->addWidget(new QLabel("触发源"));
    kind->addItem("不触发","none");kind->addItem("SETUP 字段","setup");
    kind->addItem("DATA 规则","data");kind->addItem("总线事件","bus");
    kind->addItem("高级事件序列","advanced");
    row->addWidget(kind);row->addWidget(aux);row->addStretch();
    layout->addLayout(row);
    bus->addItem("Reset 复位候选","reset");bus->addItem("Suspend 挂起","suspend");bus->addItem("Resume 恢复","resume");
    layout->addWidget(note);
    layout->addWidget(setup);layout->addWidget(data);layout->addWidget(bus);layout->addWidget(events);
    layout->addStretch();
    pages->addWidget(filters);pages->addWidget(trigger);pages->addWidget(window);pages->addWidget(management);
    auto bottom=new QHBoxLayout;
    summary->setWordWrap(true);summary->setMinimumHeight(34);
    bottom->addWidget(summary,1);bottom->addWidget(cancel);bottom->addWidget(apply);
    apply->setObjectName("go");body->addLayout(bottom);
    management->load=[this](const QString &raw){
        auto d=Draft::parse(raw);
        compile(raw,fs);
        load(d);go(d.source==Source::None?Filter:Trigger);
    };
    connect(presets,qOverload<int>(&QComboBox::activated),this,[this](int i){
        if(!presets->itemData(i).isValid()){refresh();return;}
        try{management->load(presets->itemData(i).toString());}
        catch(const Failure &e){refresh();QMessageBox::warning(this,"无法加载预设",e.text);}
    });
    connect(kind,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{
        if(loading)return;
        renderSource(true);refresh();
    });
    connect(aux,&QCheckBox::toggled,this,[this]{
        if(!loading){renderSource(false);refresh();}
    });
    connect(bus,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{refresh();});
    filters->changed=data->changed=setup->changed=events->changed=window->changed=[this]{refresh();};
    connect(apply,&QPushButton::clicked,this,[this]{
        try{commit(json());}
        catch(const Failure &e){summary->setText(e.text);summary->setStyleSheet("color:#be3041");}
    });
}
void PolicyEditor::begin(const Draft &d,bool fullSpeed,TrafficSnapshot snapshot,std::shared_ptr<const Session> file,
                         const Stats &stats,std::optional<control::Record> packet){
    fs=fullSpeed;report=std::move(snapshot);
    management->bind(std::move(file),stats);
    load(d,packet);go(d.source==Source::None?Filter:Trigger);
}
void PolicyEditor::release(){
    loading=true;report.reset();setup->begin({},{});
    validated.clear();validationError.clear();management->bind({},{});management->updatePolicy({});loading=false;
}
void PolicyEditor::go(int page){
    navigation->button(page)->setChecked(true);pages->setCurrentIndex(page);
}
int PolicyEditor::presetIndex(const QString &text)const{
    if(text.isEmpty())return -1;
    return presetBanks.value(compile(text,false).registers(),-1);
}
QString PolicyEditor::presetId(const QString &text)const{
    auto i=presetIndex(text);
    return i<0?"custom":presets->itemData(i,Qt::UserRole+1).toString();
}
PolicyEditor::Source PolicyEditor::source()const{return Source(kind->currentIndex());}
void PolicyEditor::load(const Draft &d,std::optional<control::Record> packet){
    loading=true;
    filters->begin(d);data->begin(d.triggers);window->begin(d);
    kind->setCurrentIndex(int(d.source));bus->setCurrentIndex(bus->findData(d.bus));
    setup->begin(d.pattern,report,packet);
    aux->setChecked(d.source==Source::Data && !d.steps.isEmpty());
    events->begin(d.steps.isEmpty()?QJsonArray{QJsonObject{{"event","packet"}}}:d.steps);
    renderSource(false);loading=false;refresh();
}
void PolicyEditor::renderSource(bool defaults){
    auto type=source();
    aux->setVisible(type==Source::Data);
    setup->setVisible(type==Source::Setup);bus->setVisible(type==Source::Bus);
    data->setVisible(type==Source::Data);
    events->setVisible(type==Source::Advanced || (type==Source::Data && aux->isChecked()));
    window->enableTiming(type!=Source::None,defaults && type==Source::Setup);
    note->setVisible(type!=Source::Setup);
    note->setText(QStringList{"按时长采集，不启用触发。","",
        "与数据过滤共享四条规则，按行号首次命中生效。地址留空匹配全部，端点用逗号分隔。",
        "选择一个总线事件触发。采集前后时长在采集窗口页设置。",
        "支持最多四步事件，可配置载荷掩码、时间限制和动作。切换触发源只应用当前选择。"
    }.at(kind->currentIndex()));
}
Draft PolicyEditor::collect(){
    Draft d;d.source=source();
    filters->write(d);window->write(d);
    if(d.source==Source::Data)d.triggers=data->rules();
    if(d.source==Source::Setup)d.pattern=setup->pattern();
    if(d.source==Source::Bus)d.bus=bus->currentData().toString();
    if(d.source==Source::Advanced || (d.source==Source::Data && aux->isChecked()))d.steps=events->sequence();
    return d;
}
QString PolicyEditor::json(){return collect().json(fs);}
void PolicyEditor::refresh(){
    if(loading)return;
    QScopedValueRollback<bool> guard(loading,true);
    for(int i=0;i<4;++i){
        filters->table->reserve(i,source()==Source::Data && data->active(i));
        data->reserve(i,filters->table->active(i));
    }
    QString text;
    validationError.clear();
    try{
        auto d=collect();
        text=d.json(fs);
        summary->setText(d.summary());summary->setStyleSheet("color:#146c64");
    }catch(const Failure &e){
        validationError=e.text;
        summary->setText(validationError);summary->setStyleSheet("color:#be3041");
    }
    apply->setEnabled(!text.isEmpty());
    int i=presetIndex(text);
    presets->setCurrentIndex(i<0?presets->count()-1:i);
    validated=text;management->updatePolicy(text);
}
}
