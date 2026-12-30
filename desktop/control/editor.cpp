#include "editor.h"
#include <QtConcurrent/QtConcurrentRun>

namespace scopeui {
using namespace uba;
using namespace uba::control;
namespace {
class HexBox final:public QSpinBox {
    QString textFromValue(int value)const override{return hex(value,maximum()==255?2:4);}
public:
    HexBox(){setDisplayIntegerBase(16);setPrefix("0x");}
};
QSpinBox *number(int max,int min=0,bool hexadecimal=false){
    QSpinBox *box=hexadecimal?new HexBox:new QSpinBox;
    box->setRange(min,max);
    return box;
}
QLabel *label(QString text,QString style="hint"){
    auto l=new QLabel(text);l->setObjectName(style);return l;
}
}
SetupEditor::SetupEditor(){
    auto panel=new QVBoxLayout(this);
    panel->setContentsMargins(0,0,0,0);panel->setSpacing(8);
    auto heading=new QHBoxLayout;
    heading->addWidget(label("EP0   ·   设备地址","title"));
    address=number(127,-1);address->setSpecialValueText("任意");
    heading->addWidget(address);heading->addStretch();
    connect(address,qOverload<int>(&QSpinBox::valueChanged),this,[this]{refresh();});
    origin=label({});heading->addWidget(origin);panel->addLayout(heading);
    auto card=new QFrame;card->setObjectName("detail");
    auto grid=new QGridLayout(card);grid->setContentsMargins(16,8,16,8);grid->setHorizontalSpacing(20);
    grid->setVerticalSpacing(5);grid->setColumnStretch(3,1);
    grid->addWidget(label("匹配字段"),0,0);grid->addWidget(label("字段值"),0,1);
    grid->addWidget(label("取消勾选表示任意值"),0,2,1,2);
    QStringList keys{"bmRequestType","bRequest","wValue","wIndex","wLength"};
    for(int i=0;i<5;++i){
        auto &f=fields[i];
        f.match=new QCheckBox(keys.at(i));f.value=number(i<2?255:65535,0,i!=4);
        f.value->setObjectName(keys.at(i));f.value->setMinimumWidth(120);
        if(i==4)f.value->setSuffix(" B");
        grid->addWidget(f.match,i+1,0);grid->addWidget(f.value,i+1,1);
        if(i>=2){
            f.low=new QCheckBox("低字节");f.high=new QCheckBox("高字节");
            grid->addWidget(f.low,i+1,2);grid->addWidget(f.high,i+1,3);
            for(auto sub:{f.low,f.high})connect(sub,&QCheckBox::clicked,this,[&f,this]{
                f.match->setChecked(f.low->isChecked() || f.high->isChecked());refresh();
            });
        }
        connect(f.match,&QCheckBox::clicked,this,[&f,this](bool on){
            if(f.low){f.low->setChecked(on);f.high->setChecked(on);}
            refresh();
        });
        connect(f.value,qOverload<int>(&QSpinBox::valueChanged),this,[this]{refresh();});
    }
    direction=label({});request=label({});
    grid->addWidget(direction,1,2,1,2);grid->addWidget(request,2,2,1,2);
    wire=new QLineEdit;wire->setObjectName("expr");wire->setMaxLength(80);
    grid->addWidget(new QLabel("线上字节"),6,0);grid->addWidget(wire,6,1,1,3);
    connect(wire,&QLineEdit::textEdited,this,[this](QString s){
        try{
            auto p=Pattern::parse(s);p.address=draft.address;load(p,true);
        }catch(const Failure &e){error=e.text;delay.stop();++revision;hits->clear();jump->setEnabled(false);
            notice->setStyleSheet("color:#be3041");notice->setText(error);
            if(changed)changed();}
    });
    panel->addWidget(card);
    auto row=new QHBoxLayout;
    notice=label({});notice->setWordWrap(true);
    hits=new QComboBox;hits->setMinimumWidth(122);hits->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    jump=new QPushButton("定位");
    row->addWidget(notice,1);row->addWidget(hits);row->addWidget(jump);panel->addLayout(row);
    connect(jump,&QPushButton::clicked,this,[this]{if(locate)locate(hits->currentData().toULongLong());});
    delay.setInterval(130);delay.setSingleShot(true);
    connect(&delay,&QTimer::timeout,this,&SetupEditor::preview);
}
void SetupEditor::begin(const Pattern &p,TrafficSnapshot snapshot,std::optional<Record> packet){
    report=std::move(snapshot);source=std::move(packet);
    origin->setText(source?QString("SETUP #%1   ·   DATA0 #%2").arg(source->first).arg(source->seq):"全部已选字节同时匹配");
    load(p);
}
SetupEditor::Pattern SetupEditor::pattern()const{
    require(error.isEmpty(),error);return draft;
}
void SetupEditor::showEvent(QShowEvent *e){
    QWidget::showEvent(e);
    if(previewPending && error.isEmpty())delay.start();
}
void SetupEditor::load(const Pattern &t,bool typing){
    loading=true;draft=t;
    address->setValue(t.address);
    auto &q=t.fields;
    int values[]={q.type,q.request,q.value,q.index,q.size};
    int mask=t.enabled;
    for(int i=0;i<5;++i){
        auto &f=fields[i];
        f.value->setValue(values[i]);f.match->setChecked(mask&(i<2?1:3));
        if(f.low){f.low->setChecked(mask&1);f.high->setChecked(mask&2);}
        mask>>=i<2?1:2;
    }
    loading=false;refresh(typing);
}
void SetupEditor::refresh(bool typing){
    if(loading)return;
    auto &p=draft;
    p.address=address->value();
    auto &q=p.fields;
    q={fields[0].value->value(),fields[1].value->value(),fields[2].value->value(),
       fields[3].value->value(),fields[4].value->value()};
    p.enabled=0;
    int shift=0;
    for(auto &f:fields){
        f.value->setEnabled(f.match->isChecked());
        if(f.low){
            p.enabled|=(f.low->isChecked()+2*f.high->isChecked())<<shift;shift+=2;
        }else p.enabled|=int(f.match->isChecked())<<shift++;
    }
    if(!typing)wire->setText(p.text());
    direction->setText(p.enabled&1?q.description():"任意方向、类型及接收者");
    bool same=source && (p.address<0 || p.address==source->address) && q.type==source->fields.type &&
        q.request==source->fields.request && q.index==source->fields.index && (p.enabled&48)==48;
    request->setText((p.enabled&3)==3?(same?source->diagnosis.name():requestCode(q)):"任意或部分匹配");
    error.clear();++revision;
    notice->setStyleSheet("color:#16716b");hits->clear();jump->setEnabled(false);
    notice->setText(report?"正在检索当前归档…":"打开归档后可预览匹配结果");
    previewPending=bool(report);
    if(previewPending && isVisible())delay.start();
    if(changed)changed();
}
void SetupEditor::preview(){
    if(!previewPending || !report || !error.isEmpty())return;
    previewPending=false;
    const auto pattern=draft;
    struct Result {QVector<u64> rows;QString error;};
    auto watcher=new QFutureWatcher<Result>(this);
    connect(watcher,&QFutureWatcher<Result>::finished,this,[this,id=revision,watcher]{
        watcher->deleteLater();
        if(id!=revision)return;
        auto r=watcher->result();
        hits->clear();
        if(!r.error.isEmpty()){notice->setText(r.error);return;}
        notice->setText(QString("当前归档匹配 %1 笔%2   ·   应用后手动开始采集").arg(r.rows.size()).arg(r.rows.size()>512?"（列出前 512 笔）":""));
        for(auto n:r.rows.mid(0,512))hits->addItem("DATA0 #"+QString::number(n),n);
        jump->setEnabled(!r.rows.isEmpty() && bool(locate));
    });
    watcher->setFuture(QtConcurrent::run([s=report,pattern]{
        Result r;
        try{r.rows=matches(*s,pattern);}catch(const Failure &e){r.error=e.text;}
        return r;
    }));
}
}
