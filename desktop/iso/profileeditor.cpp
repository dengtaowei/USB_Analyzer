#include "profileeditor.h"

namespace scopeui {
using namespace uba;
using namespace uba::iso;
namespace {
QLabel *label(QString text,const QString &style){
    auto out=new QLabel(text);out->setObjectName(style);return out;
}
void editable(QComboBox *box,int min,int max){
    box->setEditable(true);
    box->setInsertPolicy(QComboBox::NoInsert);
    box->setValidator(new QIntValidator(min,max,box));
}
void field(QGridLayout *grid,int row,int col,QString name,QWidget *value){
    auto text=new QLabel(name);
    text->setBuddy(value);
    grid->addWidget(text,row,col*2);
    grid->addWidget(value,row,col*2+1);
    grid->setColumnStretch(col*2+1,1);
}
QString title(const QJsonObject &o){
    int ep=o["endpoint"].toInt();
    return QString("%1   ·   %2\n设备 %3    EP%4 %5").arg(o["kind"].toString(),o["speed"].toString())
        .arg(o["address"].toInt()).arg(ep&15).arg(ep&128?"IN":"OUT");
}
int number(QComboBox *box){
    bool ok=false;
    int n=box->currentText().toInt(&ok);
    return ok?n:-1;
}
}

ProfileEditor::ProfileEditor(const SurveyResult &data,const QJsonArray &current,QWidget *parent)
    :QDialog(parent),survey(data),draft(current){
    setWindowTitle("指定等时端点");
    setObjectName("root");
    setStyleSheet("QDialog#root{background:#edf2f7;} QListWidget{border:0;background:white;outline:none;}"
                  "QListWidget::item{padding:8px;border-radius:5px;} QListWidget::item:selected{background:#d3edff;color:#183753;}"
                  "QDoubleSpinBox{background:white;border:1px solid #c9d6e4;border-radius:5px;min-height:30px;padding:0 9px;}");
    resize(828,555);
    auto root=new QGridLayout(this);
    root->setSpacing(12);
    auto sidebar=new QFrame;sidebar->setObjectName("detail");
    auto left=new QVBoxLayout(sidebar);
    left->addWidget(label("手动端点","title"));
    list->setMinimumWidth(164);sidebar->setMaximumWidth(218);
    left->addWidget(list);
    left->addWidget(add);left->addWidget(remove);
    root->addWidget(sidebar,0,0);root->addWidget(form,0,1);root->setColumnStretch(1,1);
    buildForm();
    error->setObjectName("warn");error->setTextFormat(Qt::PlainText);error->setWordWrap(true);
    root->addWidget(error,1,0,1,2);
    auto bar=new QHBoxLayout;
    auto load=new QPushButton("导入 JSON"),save=new QPushButton("导出 JSON");
    auto ok=new QPushButton("确定"),cancel=new QPushButton("取消");
    ok->setObjectName("go");ok->setDefault(true);
    bar->addWidget(load);bar->addWidget(save);bar->addStretch();
    bar->addWidget(label("确定后重新分析当前归档","hint"));
    bar->addWidget(ok);bar->addWidget(cancel);
    root->addLayout(bar,2,0,1,2);
    connect(list,&QListWidget::currentRowChanged,this,[this](int i){saveRow();select(i);});
    connect(add,&QPushButton::clicked,this,&ProfileEditor::addRow);
    connect(remove,&QPushButton::clicked,this,[this]{
        if(row<0)return;
        draft.removeAt(row);refresh(qMin(row,draft.size()-1));
    });
    connect(load,&QPushButton::clicked,this,&ProfileEditor::importFile);
    connect(save,&QPushButton::clicked,this,&ProfileEditor::exportFile);
    connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
    connect(ok,&QPushButton::clicked,this,[this]{
        // Removing the last row explicitly restores enumeration-only analysis.
        if(draft.isEmpty()){formats.clear();accept();return;}
        saveRow();
        try{
            formats=parseProfile(draft);
            accept();
        }catch(const Failure &e){error->setText(e.text);}
    });
    if(draft.isEmpty())addRow();else refresh(0);
}

void ProfileEditor::buildForm(){
    form->setObjectName("detail");
    auto layout=new QVBoxLayout(form);
    layout->setContentsMargins(16,14,16,14);layout->setSpacing(10);
    layout->addWidget(label("端点与传输","title"));
    auto common=new QGridLayout;layout->addLayout(common);
    kind->addItems({"UAC1","UAC2","UVC","Feedback","ISO"});
    editable(address,1,127);editable(endpoint,1,15);
    for(int a:survey.addresses.keys())address->addItem(QString::number(a));
    direction->addItems({"OUT","IN"});speed->addItems({"FS","HS"});
    interval->setRange(1,16);packet->setSuffix(" B");
    period->setObjectName("tag");
    field(common,0,0,"协议类型",kind);field(common,0,1,"USB 速度",speed);
    field(common,1,0,"设备地址",address);field(common,1,1,"端点编号",endpoint);
    field(common,2,0,"传输方向",direction);field(common,2,1,"最大包长",packet);
    field(common,3,0,"bInterval",interval);field(common,3,1,"每周期事务数",transactions);
    common->addWidget(period,4,1,1,3);
    for(auto box:{iface,alt}){box->setRange(-1,255);box->setSpecialValueText("未知");}
    field(common,5,0,"接口号",iface);field(common,5,1,"备用设置",alt);
    auto hints=new QFrame;hints->setObjectName("tools");
    auto info=new QVBoxLayout(hints);
    observed->setObjectName("hint");recommendation->setObjectName("tag");
    info->addWidget(observed);info->addWidget(recommendation);
    info->addWidget(label("推荐值来自抓包，可能包含非等时传输。请按设备参数核对并修改。","hint"));
    layout->addWidget(hints);
    auto audio=new QWidget,video=new QWidget;
    auto pcm=new QGridLayout(audio),uvc=new QGridLayout(video);
    pcm->setContentsMargins(0,0,0,0);uvc->setContentsMargins(0,0,0,0);
    pcm->addWidget(label("音频参数  ·  PCM","title"),0,0,1,4);
    editable(rate,0,10000000);editable(channels,1,255);
    rate->addItems({"8000","11025","16000","22050","24000","32000","44100","48000","88200","96000","176400","192000","384000"});
    channels->addItems({"1","2","4","6","8","16"});
    bits->addItems({"8","16","24","32"});slot->addItems({"1","2","3","4"});
    field(pcm,1,0,"采样率 (Hz)",rate);field(pcm,1,1,"声道数",channels);
    field(pcm,2,0,"有效位宽 (bit)",bits);field(pcm,2,1,"每声道字节数 (B)",slot);
    uvc->addWidget(label("视频参数  ·  UVC","title"),0,0,1,4);
    encoding->addItems({"MJPEG","YUY2",""});
    width->setRange(0,65535);height->setRange(0,65535);
    fps->setDecimals(3);fps->setRange(0,10000000);fps->setSpecialValueText("未指定");
    field(uvc,1,0,"视频格式",encoding);field(uvc,1,1,"帧率 (fps)",fps);
    field(uvc,2,0,"宽度 (px)",width);field(uvc,2,1,"高度 (px)",height);
    specific->addWidget(audio);specific->addWidget(video);specific->addWidget(new QWidget);
    specific->setMinimumHeight(115);
    layout->addWidget(specific);layout->addStretch();

    connect(kind,&QComboBox::currentTextChanged,this,[this](QString text){
        specific->setCurrentIndex(text.startsWith("UAC")?0:text=="UVC"?1:2);
        updateTitle();
    });
    connect(address,&QComboBox::currentTextChanged,this,[this]{
        if(filling)return;
        endpoints(0);suggest(Change::Endpoint);
    });
    connect(endpoint,&QComboBox::currentTextChanged,this,[this]{suggest(Change::Endpoint);});
    connect(direction,&QComboBox::currentTextChanged,this,[this]{suggest(Change::Direction);});
    connect(speed,&QComboBox::currentTextChanged,this,[this]{suggest(Change::Speed);});
    connect(interval,qOverload<int>(&QSpinBox::valueChanged),this,&ProfileEditor::updatePeriod);
}

void ProfileEditor::updatePeriod(){
    const int us=(speed->currentText()=="FS"?1000:125)*(1<<(interval->value()-1));
    period->setText(QString("服务周期   %1 μs").arg(us));
}
void ProfileEditor::updateSpeed(){
    bool high=speed->currentText()=="HS";
    packet->setRange(1,high?1024:1023);
    transactions->setRange(1,high?3:1);transactions->setEnabled(high);
    updatePeriod();
}

void ProfileEditor::endpoints(int n){
    QSignalBlocker blocked(endpoint);
    endpoint->clear();
    for(const auto &c:survey.candidates)if(c.address==number(address)){
        auto value=QString::number(c.endpoint&15);
        if(endpoint->findText(value)<0)endpoint->addItem(value);
    }
    if(n)endpoint->setCurrentText(QString::number(n));
    else if(!endpoint->count())endpoint->setEditText("1");
}

void ProfileEditor::suggest(Change change){
    if(filling)return;
    const bool selectDirection=change==Change::Endpoint;
    const bool selectSpeed=selectDirection || change==Change::Direction;
    QSignalBlocker d(direction),s(speed);
    int addr=number(address),ep=number(endpoint);
    int mask=survey.addresses.value(addr,survey.speeds);
    if(selectSpeed && (mask==2 || mask==4))speed->setCurrentIndex(mask==4);
    const Candidate *match=nullptr;
    QStringList choices;
    for(const auto &c:survey.candidates){
        if(c.address!=addr || (c.endpoint&15)!=ep)continue;
        QString dir=c.endpoint&128?"IN":"OUT";
        if(!choices.contains(dir))choices.append(dir);
        if(!selectDirection && direction->currentText()!=dir)continue;
        if(!selectSpeed && c.speed!=speed->currentIndex()+1)continue;
        if(!match)match=&c;
    }
    if(match){
        direction->setCurrentIndex(bool(match->endpoint&128));
        speed->setCurrentIndex(match->speed-1);
    }
    updateSpeed();updateTitle();
    if(!match){
        observed->setText(choices.isEmpty()?"当前归档未观察到该端点":("该端点观察到的方向   "+choices.join(" / ")));
        observed->setToolTip({});
        recommendation->setText("无匹配数据，请手动填写参数。");
        return;
    }
    const auto &c=*match;
    if(change!=Change::Restore){
        if(c.interval)interval->setValue(c.interval);
        if(c.maxPacket())packet->setValue(c.maxPacket());
        if(c.transactions)transactions->setValue(c.transactions);
    }
    QStringList lengths;
    for(auto it=c.lengths.cbegin();it!=c.lengths.cend();++it)
        lengths<<QString("%1 B × %2").arg(it.key()).arg(it.value());
    observed->setToolTip(lengths.join("\n"));
    auto hist=lengths.isEmpty()?QString("无有效数据包"):lengths.mid(0,2).join("，");
    if(lengths.size()>2)hist+=" …";
    observed->setText(QString("实测  %1  ·  %2  ·  周期 %3  ·  %4").arg(speed->currentText(),choices.join("/"),
        c.periodUs?QString::number(c.periodUs,'f',3)+" μs":"未知",hist));
    auto value=[](int n){return n?QString::number(n):QString("未知");};
    recommendation->setText(QString("推荐  bInterval %1   ·   最大包长 %2 B   ·   每周期事务数 %3")
                            .arg(value(c.interval),value(c.maxPacket()),value(c.transactions)));
}

void ProfileEditor::addRow(){
    saveRow();
    if(draft.size()>=32)return;
    Format f;f.iface=f.alt=-1;f.kind=Kind::Audio;f.version=1;f.rate=48000;f.channels=2;f.slot=2;f.bits=16;
    f.addr=survey.addresses.isEmpty()?1:survey.addresses.firstKey();
    f.endpoint=1;f.speed=survey.speeds==2?1:2;f.maxPacket=192;
    auto used=[this](int addr,int ep){
        for(const auto &v:draft){
            auto o=v.toObject();
            if(o["address"].toInt()==addr && o["endpoint"].toInt()==ep)return true;
        }
        return false;
    };
    for(const auto &c:survey.candidates){
        if(used(c.address,c.endpoint))continue;
        f.addr=c.address;f.endpoint=c.endpoint;f.speed=c.speed;
        break;
    }
    while(f.endpoint<15 && used(f.addr,f.endpoint))++f.endpoint;
    draft.append(profileJson({f}).first());
    refresh(draft.size()-1);
    suggest(Change::Speed);
}

void ProfileEditor::refresh(int index){
    QSignalBlocker blocked(list);
    list->clear();
    for(const auto &v:draft)list->addItem(title(v.toObject()));
    list->setCurrentRow(index);select(index);
    add->setEnabled(draft.size()<32);remove->setEnabled(index>=0);
    form->setEnabled(index>=0);
    error->setText(index<0?"已移除所有手动端点，确定后仅按 USB 枚举识别。":"");
}
void ProfileEditor::select(int index){
    row=index;
    if(row<0)return;
    filling=true;
    auto o=draft.at(row).toObject();
    kind->setCurrentText(o["kind"].toString());
    address->setCurrentText(QString::number(o["address"].toInt()));
    int ep=o["endpoint"].toInt();
    endpoints(ep&15);
    direction->setCurrentIndex(bool(ep&128));
    speed->setCurrentText(o["speed"].toString());updateSpeed();
    iface->setValue(o["interface"].toInt(-1));alt->setValue(o["alt"].toInt(-1));
    interval->setValue(o["interval"].toInt());
    packet->setValue(o["max_packet"].toInt());transactions->setValue(o["transactions"].toInt());
    rate->setCurrentText(QString::number(o["sample_rate"].toInt(48000)));
    channels->setCurrentText(QString::number(o["channels"].toInt(2)));
    // Keep existing profiles with non-preset PCM widths and video encodings editable.
    auto selectValue=[](QComboBox *box,QString value){
        if(box->findText(value)<0)box->addItem(value);
        box->setCurrentText(value);
    };
    selectValue(bits,QString::number(o["bits"].toInt(16)));
    selectValue(slot,QString::number(o["slot_bytes"].toInt(2)));
    selectValue(encoding,o["encoding"].toString("MJPEG"));
    width->setValue(o["width"].toInt(1920));height->setValue(o["height"].toInt(1080));
    frameInterval=o["frame_interval_100ns"].toInt(333333);
    fps->setValue(frameInterval?1e7/frameInterval:0);
    initialFps=fps->value();
    filling=false;
    suggest(Change::Restore);
}
void ProfileEditor::updateTitle(){
    if(!filling && row>=0)list->item(row)->setText(title(fields()));
}
QJsonObject ProfileEditor::fields() const{
    int ep=number(endpoint);
    if(ep<1 || ep>15)ep=0;
    else if(direction->currentIndex()==1)ep+=128;
    QJsonObject o{{"kind",kind->currentText()},{"address",number(address)},{"endpoint",ep},
        {"speed",speed->currentText()},{"interval",interval->value()},{"max_packet",packet->value()},
        {"transactions",transactions->value()}};
    if(iface->value()>=0)o["interface"]=iface->value();
    if(alt->value()>=0)o["alt"]=alt->value();
    if(kind->currentText().startsWith("UAC")){
        o["channels"]=number(channels);o["sample_rate"]=number(rate);
        o["bits"]=number(bits);o["slot_bytes"]=number(slot);
    }else if(kind->currentText()=="UVC"){
        o["encoding"]=encoding->currentText();o["width"]=width->value();o["height"]=height->value();
        // Preserve the original 100 ns value when only another field was edited.
        o["frame_interval_100ns"]=fps->value()==initialFps?frameInterval:
                                    fps->value()?double(qRound64(1e7/fps->value())):0.;
    }
    return o;
}
void ProfileEditor::saveRow(){
    if(row>=0)draft[row]=fields();
}
void ProfileEditor::importFile(){
    auto path=QFileDialog::getOpenFileName(this,"导入端点配置",{},"JSON (*.json)");
    if(path.isEmpty())return;
    try{
        draft=profileJson(readProfile(path));refresh(0);
    }catch(const Failure &e){error->setText(e.text);}
}
void ProfileEditor::exportFile(){
    saveRow();
    try{
        const auto profile=QJsonDocument(profileJson(parseProfile(draft)));
        auto data=profile.toJson();
        if(data.size()>65536)data=profile.toJson(QJsonDocument::Compact);
        auto path=QFileDialog::getSaveFileName(this,"导出端点配置","endpoints.json","JSON (*.json)");
        if(path.isEmpty())return;
        require(path.endsWith(".json",Qt::CaseInsensitive) && !QFileInfo(path).isSymLink(),
                "请选择 .json 文件，不能覆盖归档或符号链接");
        QSaveFile out(path);
        require(out.open(QIODevice::WriteOnly) && out.write(data)==data.size() && out.commit(),"无法写入端点配置 "+path);
        error->clear();
    }catch(const Failure &e){error->setText(e.text);}
}
}
