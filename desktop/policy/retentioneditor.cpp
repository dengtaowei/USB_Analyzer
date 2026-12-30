#include "retentioneditor.h"


using namespace uba;
namespace scopeui {
namespace {

const QStringList directions={"both","in","out","setup"};
QString join(const QJsonArray &a){
    QStringList parts;
    for(auto x:a)parts<<x.toVariant().toString();
    return parts.join(",");
}
QComboBox *combo(const QTableWidget *t,int i,int c){
    return static_cast<QComboBox*>(t->cellWidget(i,c));
}
}
RetentionEditor::RetentionEditor(){
    auto root=new QVBoxLayout(this);
    root->setContentsMargins(0,2,0,2);
    auto row=new QHBoxLayout;
    root->addLayout(row);
    auto option=[&](QString name){
        auto b=new QCheckBox(name);
        row->addWidget(b);
        connect(b,&QCheckBox::toggled,this,[this]{refresh();});
        return b;
    };
    sof=option("稳定 SOF");lpm=option("重复 LPM");in=option("IN → NAK");ping=option("PING → NAK");
    row->addWidget(new QLabel("轮询地址"));
    address=new QSpinBox;address->setRange(0,127);address->setSpecialValueText("全部");row->addWidget(address);
    connect(address,QOverload<int>::of(&QSpinBox::valueChanged),this,[this]{refresh();});
    period->addItem("无损压缩",0);
    for(auto ms:{10,100,1000})period->addItem(QString("汇总 %1 ms").arg(ms),ms);
    row->addWidget(period);row->addStretch();
    connect(period,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{refresh();});
    root->addSpacing(12);
    root->addWidget(new QLabel("保留与截短    ·    四条规则与 DATA 触发共享，按行号从上到下首次命中生效。"));
    root->addWidget(table);
    auto hint=new QLabel("地址留空匹配全部，端点和 PID 用逗号分隔。截短的载荷无法恢复，掩码与匹配值按小端填写。");
    hint->setObjectName("hint");root->addWidget(hint);root->addStretch();
    table->changed=[this]{refresh();};
}
RuleTable::RuleTable(bool isTrigger):QTableWidget(4,10),trigger(isTrigger){
    auto table=this;
    table->setStyleSheet("QTableWidget {gridline-color:#d9e4ef;}");
    table->setHorizontalHeaderLabels({"动作","方向","地址","端点","DATA PID","最短 B","最长 B","偏移 B","掩码 HEX","匹配值 HEX"});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->setDefaultSectionSize(32);
    table->setFixedHeight(4*32+table->horizontalHeader()->sizeHint().height()+8);
    table->setToolTip("地址留空匹配全部。端点与 PID 以逗号分隔，示例 1,2 和 DATA0,DATA1。长度不含 PID 和 CRC。"
                      "偏移从 0 开始。掩码和匹配值按小端输入，字节 80 06 对应掩码 FFFF、匹配值 0680。");
    for(int i=0;i<4;++i){
        for(int j=0;j<2;++j){
            auto box=new QComboBox;
            if(!j){
                box->addItem("停用","");
                if(trigger)box->addItem("触发","trigger");
                else{box->addItem("保留","keep");box->addItem("截短","slice");}
            }
            else box->addItems({"双向","IN","OUT","SETUP"});
            table->setCellWidget(i,j,box);
            connect(box,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{if(changed)changed();});
        }
        for(int j=2;j<10;++j)table->setItem(i,j,new QTableWidgetItem);
    }
    connect(table,&QTableWidget::itemChanged,this,[this]{if(changed)changed();});
}
void RuleTable::load(int i,const QJsonObject &r){
    auto table=this;
    auto action=combo(table,i,0);
    action->setCurrentIndex(action->findData(r["action"].toString()));
    combo(table,i,1)->setCurrentIndex(directions.indexOf(r["direction"].toString("both")));
    auto set=[&](int j,QString x){table->item(i,j)->setText(x);};
    set(2,r["address"].toVariant().toString());set(3,join(r["endpoints"].toArray()));set(4,join(r["pids"].toArray()));
    int j=5;
    for(QString k:{"min_payload","max_payload","offset","mask","value"}){
        set(j,r.contains(k)?(j>=8?hex(u64(r[k].toDouble()),8):r[k].toVariant().toString()):"");
        ++j;
    }
}
void RuleTable::begin(const policy::Rules &rules){
    for(int i=0;i<4;++i)load(i,rules[i]);
}
bool RuleTable::active(int i)const{
    return combo(this,i,0)->currentIndex()>0;
}
void RuleTable::reserve(int i,bool taken){
    if(active(i))taken=false;
    auto action=combo(this,i,0);
    action->setItemText(0,taken?(trigger?"过滤占用":"触发占用"):"停用");
    action->setEnabled(!taken);combo(this,i,1)->setEnabled(!taken);
    for(int j=2;j<10;++j){
        auto cell=item(i,j);
        auto flags=cell->flags();flags.setFlag(Qt::ItemIsEnabled,!taken);
        if(flags!=cell->flags())cell->setFlags(flags);
    }
}
void RetentionEditor::begin(const policy::Draft &d){
    const auto &original=d.options;
    table->begin(d.filters);
    sof->setChecked(original["sof"].toBool());lpm->setChecked(original["lpm"].toBool());
    in->setChecked(original["in_nak"].toBool());ping->setChecked(original["ping_nak"].toBool());
    address->setValue(original["poll_address"].toInt());
    period->setCurrentIndex(period->findData(original["nak_summary_ms"].toInt()));
    refresh();
}
void RetentionEditor::write(policy::Draft &d)const{
    d.filters=table->rules();
    auto &obj=d.options;
    if(sof->isChecked())obj["sof"]=true;
    if(lpm->isChecked())obj["lpm"]=true;
    if(in->isChecked())obj["in_nak"]=true;
    if(ping->isChecked())obj["ping_nak"]=true;
    if(address->value())obj["poll_address"]=address->value();
    if((in->isChecked() || ping->isChecked()) && period->currentIndex())obj["nak_summary_ms"]=period->currentData().toInt();
}
policy::Rules RuleTable::rules()const{
    auto table=this;
    policy::Rules rules;
    for(int i=0;i<4;++i){
        auto action=combo(table,i,0)->currentIndex();
        if(action<=0)continue;
        QJsonObject r{{"action",combo(table,i,0)->currentData().toString()},{"direction",directions.at(combo(table,i,1)->currentIndex())}};
        auto cell=[&](int j){return table->item(i,j)->text().trimmed();};
        auto number=[i](QString s,int base){
            bool ok=false;
            auto n=s.trimmed().toUInt(&ok,base);
            require(ok && !s.trimmed().startsWith('-'),QString("第 %1 行的数值无效").arg(i+1));
            return double(n);
        };
        if(!cell(2).isEmpty())r["address"]=number(cell(2),10);
        for(int j=3;j<=4;++j)if(!cell(j).isEmpty()){
            QJsonArray a;
            for(auto s:cell(j).split(',')){
                if(j==3)a.append(number(s,10));
                else a.append(s.trimmed().toUpper());
            }
            r[j==3?"endpoints":"pids"]=a;
        }
        int j=5;
        for(QString k:{"min_payload","max_payload","offset","mask","value"}){
            if(!cell(j).isEmpty())r[k]=number(cell(j),j>=8?16:10);
            ++j;
        }
        rules[i]=r;
    }
    return rules;
}
void RetentionEditor::refresh(){
    bool enabled=in->isChecked() || ping->isChecked();
    period->setEnabled(enabled);address->setEnabled(enabled);
    if(changed)changed();
}
}
