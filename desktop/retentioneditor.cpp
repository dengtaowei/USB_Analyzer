#include "retentioneditor.h"
#include "hardware.h"

using namespace uba;
namespace {
const QStringList ruleActions={"","keep","slice","trigger"};
const QStringList directions={"both","in","out","setup"};
QString join(const QJsonArray &a){
    QStringList parts;
    for(auto x:a)parts<<x.toVariant().toString();
    return parts.join(",");
}
QComboBox *combo(QTableWidget *t,int i,int c){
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
    row->addWidget(period);row->addStretch();row->addWidget(apply);
    connect(period,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{refresh();});
    table=new QTableWidget(4,10);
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
            if(!j)box->addItems({"停用","完整保留","截短","触发"});
            else box->addItems({"双向","IN","OUT","SETUP"});
            table->setCellWidget(i,j,box);
            connect(box,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this]{refresh();});
        }
        for(int j=2;j<10;++j)table->setItem(i,j,new QTableWidgetItem);
    }
    connect(table,&QTableWidget::itemChanged,this,[this]{refresh();});
    root->addWidget(table);
    hint=new QLabel;hint->setMinimumHeight(24);hint->setWordWrap(true);root->addWidget(hint);
}
void RetentionEditor::load(int i,const QJsonObject &r){
    combo(table,i,0)->setCurrentIndex(ruleActions.indexOf(r["action"].toString()));
    combo(table,i,1)->setCurrentIndex(directions.indexOf(r["direction"].toString("both")));
    auto set=[&](int j,QString x){table->item(i,j)->setText(x);};
    set(2,r["address"].toVariant().toString());set(3,join(r["endpoints"].toArray()));set(4,join(r["pids"].toArray()));
    int j=5;
    for(QString k:{"min_payload","max_payload","offset","mask","value"}){
        set(j,r.contains(k)?(j>=8?hex(u64(r[k].toDouble()),8):r[k].toVariant().toString()):"");
        ++j;
    }
}
void RetentionEditor::begin(const QString &json){
    CapturePolicy::fromJson(json);
    loading=true;
    original=QJsonDocument::fromJson(json.toUtf8()).object();
    sof->setChecked(original["sof"].toBool());lpm->setChecked(original["lpm"].toBool());
    in->setChecked(original["in_nak"].toBool());ping->setChecked(original["ping_nak"].toBool());
    address->setValue(original["poll_address"].toInt());
    period->setCurrentIndex(period->findData(original["nak_summary_ms"].toInt()));
    auto rules=original["rules"].toArray();
    for(int i=0;i<4;++i)load(i,rules.at(i).toObject());
    loading=false;refresh();
}
void RetentionEditor::addTrigger(const Packet &p){
    int i=0;
    while(i<4 && combo(table,i,0)->currentIndex())++i;
    require(i<4,"已有四条规则，请先停用其中一条");
    require(p.data() && !p.bad() && !p.inferred && p.addr>=0 && p.ep>=0 &&
            (p.token==In || p.token==Out || p.isSetup()),"请选择已关联到请求的有效 DATA 包");
    QJsonObject r{{"action","trigger"},{"direction",p.isSetup()?"setup":p.token==In?"in":"out"},
                  {"endpoints",QJsonArray{p.ep}},{"address",p.addr}};
    const int bytes=qMin(p.isSetup()?2:4,p.prefixSize());
    u32 mask=0,value=0;
    for(int j=0;j<bytes;++j){mask|=255u<<(8*j);value|=u32(quint8(p.raw[j+1]))<<(8*j);}
    if(mask){r["mask"]=double(mask);r["value"]=double(value);}
    else r["max_payload"]=0;
    loading=true;load(i,r);loading=false;refresh();
    table->selectRow(i);
}
QString RetentionEditor::draft()const{
    auto obj=original;
    for(auto key:{"sof","lpm","in_nak","ping_nak","poll_address","nak_summary_ms","rules"})obj.remove(key);
    if(sof->isChecked())obj["sof"]=true;
    if(lpm->isChecked())obj["lpm"]=true;
    if(in->isChecked())obj["in_nak"]=true;
    if(ping->isChecked())obj["ping_nak"]=true;
    if(address->value())obj["poll_address"]=address->value();
    if((in->isChecked() || ping->isChecked()) && period->currentIndex())obj["nak_summary_ms"]=period->currentData().toInt();
    QJsonArray rules;
    for(int i=0;i<4;++i){
        auto action=combo(table,i,0)->currentIndex();
        if(!action)continue;
        QJsonObject r{{"action",ruleActions.at(action)},{"direction",directions.at(combo(table,i,1)->currentIndex())}};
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
        rules.append(r);
    }
    if(!rules.isEmpty())obj["rules"]=rules;
    auto json=QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    CapturePolicy::fromJson(json);
    return json;
}
void RetentionEditor::refresh(){
    if(loading)return;
    if(changed)changed();
    bool enabled=in->isChecked() || ping->isChecked();
    period->setEnabled(enabled);address->setEnabled(enabled);
    try{
        auto p=CapturePolicy::fromJson(draft());
        QString note=p.summaryMs()?"非零地址与端点按管道汇总，无法恢复每次轮询的时刻。EP0 轮询可逐包还原。":
                                  "NAK 不做有损汇总。";
        if(p.statisticsOnly())note="仅统计模式不保留包。";
        if(p.slices())note+=" 截短的有效载荷无法恢复。";
        hint->setText(note+"   从上到下首次命中生效。端点、PID 用逗号分隔，十六进制按小端输入。");
        hint->setStyleSheet("color:#17655e");apply->setEnabled(true);
    }catch(const Failure &e){
        hint->setText(e.text);hint->setStyleSheet("color:#be3041");apply->setEnabled(false);
    }
}
