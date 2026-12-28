#include "wave.h"
#include "wav.h"
#include <QtConcurrent>
#include <cmath>
#include <algorithm>

namespace scopeui {
using namespace uba;
using namespace uba::iso;
Wave::Wave(QWidget *parent):QWidget(parent),player(this){
    model.changed=[this](bool selected){viewportReady(selected);};
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(4);
    auto bar=[&]{
        auto row=new QHBoxLayout;row->setSpacing(5);layout->addLayout(row);return row;
    };
    auto top=bar();
    origin->addItems({"抓包时间","首样本时间"});
    automatic->setChecked(true);
    auto reset=new QPushButton("全选");
    auto fit=new QPushButton("查看全程");
    auto focus=new QPushButton("查看选区");
    connect(fit,&QPushButton::clicked,this,[this]{if(stream && complete && stream->audio.pcm.frames)viewport(0,stream->audio.pcm.frames);});
    connect(focus,&QPushButton::clicked,this,[this]{if(complete && model.cursor.selection.end)viewport(model.cursor.selection.begin,model.cursor.selection.end);});
    for(auto w:QList<QWidget*>{channel,origin,automatic,fit,focus,reset})top->addWidget(w);
    top->addStretch();
    floor->setRange(-144,0);floor->setValue(-60);floor->setSuffix(" dBFS");
    duration->setRange(1,60000);duration->setValue(100);duration->setSuffix(" ms");
    top->addWidget(new QLabel("低电平"));top->addWidget(floor);top->addWidget(duration);
    summary->setObjectName("tag");summary->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    layout->addWidget(summary);
    plot->setMinimumHeight(112);plot->setMouseTracking(true);plot->setCursor(Qt::CrossCursor);
    plot->installEventFilter(this);layout->addWidget(plot,1);
    auto nav=bar();
    nav->addWidget(new QLabel("定位"));nav->addWidget(sof);nav->addWidget(token);nav->addWidget(data);
    nav->addStretch();auto stop=new QPushButton("停止");
    gain->setRange(-60,60);gain->setSuffix(" dB");
    nav->addWidget(play);nav->addWidget(stop);nav->addWidget(loop);
    nav->addWidget(new QLabel("增益"));nav->addWidget(gain);
    auto bottom=bar();
    tip->setObjectName("hint");tip->setTextFormat(Qt::PlainText);tip->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bottom->addWidget(tip,1);
    exportMode->addItems({"原始 PCM","按总线补静音","增益副本"});
    bottom->addWidget(exportMode);bottom->addWidget(save);
    targets={{"audioRange",plot},{"audioViewport",plot},{"audioChannel",channel},{"audioOrigin",origin},{"audioScale",automatic},
        {"audioLow",floor},{"audioGain",gain},{"audioLoop",loop},{"audioPlay",play},
        {"audioLocate",plot},{"exportWav",save},{"exportGainWav",save},{"exportFilledWav",save}};
    connect(reset,&QPushButton::clicked,this,[this]{if(stream && complete && stream->audio.pcm.frames)select(0,stream->audio.pcm.frames);});
    connect(channel,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int n){model.cursor.channel=n;player.stop();refresh();});
    connect(origin,&QComboBox::currentTextChanged,this,[this]{plot->update();});
    connect(automatic,&QCheckBox::toggled,this,[this]{refresh();});
    for(auto box:{floor,duration})connect(box,qOverload<int>(&QSpinBox::valueChanged),plot,qOverload<>(&QWidget::update));
    connect(data,&QPushButton::clicked,this,[this]{jump(model.cursor.hit.data);});
    connect(token,&QPushButton::clicked,this,[this]{jump(model.cursor.hit.token);});
    connect(sof,&QPushButton::clicked,this,[this]{jump(model.cursor.hit.sof);});
    connect(loop,&QCheckBox::toggled,this,[this](bool on){player.loop=on;});
    connect(gain,qOverload<int>(&QSpinBox::valueChanged),this,[this](int v){player.gainDb=v;});
    player.changed=[this](QString error){
        play->setText(player.state=="play"?"暂停":player.state=="pause"?"继续":"试听");
        if(!error.isEmpty())tip->setText(error);
    };
    connect(play,&QPushButton::clicked,this,[this]{
        AudioAction action{};
        action.type=player.state=="play"?AudioAction::Type::Pause:AudioAction::Type::Play;
        auto e=apply(action);
        if(!e.isEmpty())tip->setText(e);
    });
    connect(stop,&QPushButton::clicked,this,[this]{player.stop();});
    connect(save,&QPushButton::clicked,this,[this]{
        const int mode=exportMode->currentIndex();
        if(mode==2 && QMessageBox::warning(this,"增益副本","增益可能导致削波，是否另存一份 WAV？",
            QMessageBox::Ok|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Ok)return;
        auto path=QFileDialog::getSaveFileName(this,"导出选区和缺口清单",mode==2?"gain.wav":"audio.wav","WAV (*.wav)");
        if(path.isEmpty())return;
        exportSelection(path,static_cast<AudioAction::Export>(mode));
    });
}
void Wave::hideEvent(QHideEvent *e){player.stop();QWidget::hideEvent(e);}
void Wave::showStream(Snapshot snapshot,int index,bool finished){
    const Stream *next=snapshot && index>=0 && index<snapshot->streams.size()?&snapshot->streams.at(index):nullptr;
    if(report==snapshot && stream==next && complete==finished)return;
    player.stop();
    model.bind(snapshot,index);
    report=std::move(snapshot);stream=next;complete=finished;
    QSignalBlocker blocked(channel);
    channel->clear();channel->addItem("全部声道");
    saved={};wavError.clear();pendingHighlight=0;render.anchor=render.drag=-1;
    if(!stream)return;
    for(int i=1;i<=stream->fmt.channels;++i)channel->addItem(QString("声道 %1").arg(i));
    channel->setCurrentIndex(model.cursor.channel);
    const auto &pcm=stream->audio.pcm;
    save->setEnabled(!wavPending && finished && pcm.frames);play->setEnabled(finished && pcm.frames);
    if(finished && pcm.frames){
        const auto range=model.cursor.viewport;
        selectHit(model.cursor.hit);
        if(range.end)viewport(range.begin,range.end);
        else select(0,pcm.frames);
        return;
    }
    model.cursor.viewport={0,pcm.frames};
    model.slice.bins=pcm.overview;model.slice.total=model.cursor.selection=pcm.total;
    render.lowTick=pcm.total.tick;render.highTick=pcm.total.until;
    selectHit({});refresh();
}
void Wave::select(u64 first,u64 last){
    require(complete && stream,"请等待归档分析完成");
    pendingHighlight=0;
    viewport(first,last,true);
}
void Wave::viewport(Tick first,Tick last,bool updateSelection){
    columns=qMax(1,plot->width());
    if(updateSelection)player.stop();
    model.viewport({first,last},columns,updateSelection);
    if(model.busy()){
        save->setEnabled(false);play->setEnabled(false);
        tip->setText("正在读取波形…");
    }
}
void Wave::viewportReady(bool selected){
    const auto &a=stream->audio;
    save->setEnabled(!wavPending && model.cursor.selection.end);
    play->setEnabled(model.cursor.selection.end);
    if(!model.error.isEmpty()){pendingHighlight=0;tip->setText(model.error);return;}
    if(selected)selectHit(model.cursor.hit);
    const auto [first,last]=model.cursor.viewport;
    const auto &slice=model.slice;
    render.lowTick=slice.total.tick;render.highTick=slice.total.until;
    if(!first){
        if(!slice.marks.isEmpty())render.lowTick=qMin(render.lowTick,slice.marks.first().tick);
        for(const auto &item:a.controls.events())if(item.affects(stream->fmt))render.lowTick=qMin(render.lowTick,item.tick);
    }
    if(last==a.pcm.frames){
        for(const auto &item:a.controls.events())if(item.affects(stream->fmt))render.highTick=qMax(render.highTick,item.tick);
        for(const auto &g:qAsConst(slice.marks))render.highTick=qMax(render.highTick,g.tick+g.span);
    }
    refresh();
    if(pendingHighlight){
        const auto seq=pendingHighlight;
        pendingHighlight=0;
        highlight(seq);
    }
}
void Wave::reveal(const Hit &p){
    const auto range=model.reveal(stream->audio.pcm.frames,p);
    if(range.begin!=model.cursor.viewport.begin)viewport(range.begin,range.end);
    selectHit(p);
    if(!p.sof)tip->setText("此事务没有可靠的 SOF 关联，已保留 DATA 和令牌定位");
}
void Wave::selectHit(const Hit &p){
    auto &hit=model.cursor.hit;
    if(p.data && (!hit.data || !hit.sof))tip->setText("试听和导出使用选区 · 滚轮缩放 · 单击定位");
    hit=p;
    auto label=[](QPushButton *box,QString name,u64 n){
        box->setText(name+(n?" #"+QString::number(n):QString()));box->setEnabled(n);
    };
    label(data,"DATA",hit.data);label(token,"令牌",hit.token);label(sof,"SOF",hit.sof);plot->update();
}
void Wave::highlight(u64 seq){
    if(!stream || !complete)return;
    if(model.busy()){pendingHighlight=seq;return;}
    try{
        auto p=stream->audio.pcm.locate(stream->fmt,seq,true);
        if(!p.data){
            model.cursor.target=0;selectHit({});
            tip->setText(QString("DATA #%1 未映射到该流的完整 PCM").arg(seq));
            return;
        }
        reveal(p);
    }catch(const Failure &e){tip->setText(e.text);}
}
void Wave::jump(u64 seq){
    if(complete && seq && locate){model.cursor.target=seq;locate(seq);}
}
void Wave::refresh(){
    if(!stream)return;
    const auto &a=stream->audio;
    const auto &slice=model.slice;
    const auto &selection=model.cursor.selection;
    const auto [begin,end]=model.cursor.viewport;
    if(!end){
        summary->setText(a.error.isEmpty()?"无完整 PCM，查看事件和控制状态":a.error);
        tip->clear();plot->update();return;
    }
    double peak=0;
    for(int i=0;i<slice.total.levels.size();++i)if(!channel->currentIndex() || channel->currentIndex()==i+1)
        peak=qMax(peak,slice.total.levels.at(i).peak());
    render.multiplier=automatic->isChecked() && peak?qMax(1.,scale(stream->fmt)*.90/peak):1;
    summary->setText(QString("%1   选区 [%2, %3)   视图 [%4, %5)   ×%6   PCM (dBFS)    紫 控制   橙 低电平   灰 全零   红 零长   虚线 缺口")
        .arg(stream->fmt.in()?"IN":"OUT").arg(selection.begin).arg(selection.end).arg(begin).arg(end).arg(render.multiplier,0,'f',1));
    tip->setText(complete?"试听和导出使用选区 · 左拖选段 · 右拖平移 · 滚轮缩放 · 双击查看全程":"采集中，仅显示有界预览");
    plot->update();
}
const Gap *Wave::markAt(int pos)const{
    const auto &slice=model.slice;
    auto tick=render.tickAt(pos);
    for(const auto &g:slice.marks){
        if(g.span && tick>=g.tick && tick-g.tick<g.span)return &g;
    }
    for(const auto &g:slice.marks)if(qAbs(render.x(g.tick)-pos)<=1)return &g;
    return nullptr;
}
u64 Wave::frameAt(int pos)const{
    const auto &slice=model.slice;
    const auto [begin,end]=model.cursor.viewport;
    if(pos<=0 || slice.bins.isEmpty())return begin;
    if(pos>=plot->width()-1)return end-1;
    double t=render.lowTick+double(pos)*(render.highTick-render.lowTick)/(plot->width()-1);
    auto i=std::lower_bound(slice.bins.cbegin(),slice.bins.cend(),t,[](const Bin &b,double n){return b.until<=n;});
    if(i==slice.bins.cend())return end-1;
    return i->begin+qMin(i->end-i->begin-1,u64(qMax(0.,t-i->tick)*(i->end-i->begin)/qMax<u64>(1,i->until-i->tick)));
}
void Wave::paint(){
    render.width=plot->width();
    render.controlLabels.clear();
    if(!stream || !model.cursor.viewport.end || model.slice.bins.isEmpty()){
        QPainter(plot).fillRect(plot->rect(),QColor("#f5f9fc"));
        return;
    }
    render.hz=report->hz;
    render.firstSample=origin->currentIndex()!=0;
    render.floorDb=floor->value();
    render.durationMs=duration->value();
    render.paint(plot,*stream,model);
}
bool Wave::eventFilter(QObject *w,QEvent *e){
    if(w!=plot)return false;
    if(e->type()==QEvent::Paint){paint();return true;}
    const auto [begin,end]=model.cursor.viewport;
    const auto &slice=model.slice;
    if(!complete || !stream || !end || model.busy())return false;
    const auto &a=stream->audio;
    try{
        if(e->type()==QEvent::Resize && columns!=plot->width()){
            viewport(begin,end);
        }
        if(e->type()==QEvent::Wheel){
            auto wheel=static_cast<QWheelEvent*>(e);
#if QT_VERSION >= QT_VERSION_CHECK(5,14,0)
            int px=int(wheel->position().x());
#else
            int px=wheel->pos().x();
#endif
            u64 span=end-begin;
            u64 size=wheel->angleDelta().y()>0?qMax<u64>(1,span/2):qMin(a.pcm.frames,span*2);
            u64 at=frameAt(px),left=qMin(a.pcm.frames-size,at-qMin(at,u64(double(at-begin)*size/span)));
            viewport(left,left+size);return true;
        }
        if(e->type()==QEvent::MouseButtonDblClick){render.anchor=render.drag=-1;viewport(0,a.pcm.frames);return true;}
        if(e->type()==QEvent::MouseButtonPress){
            auto m=static_cast<QMouseEvent*>(e);
            render.anchor=render.drag=m->x();return true;
        }
        if(e->type()==QEvent::MouseMove){
            auto m=static_cast<QMouseEvent*>(e);render.drag=m->x();
            if(render.anchor>=0)plot->update();
            else if(auto g=markAt(render.drag))tip->setText(g->reason.startsWith("ZLP")?
                QString("零长 DATA #%1 · 无采样帧").arg(g->last):QString("缺口 · %1").arg(g->reason));
            else{
                auto n=model.frameAtTick(a.pcm,render.tickAt(render.drag));
                tip->setText(n>=begin && n<end?QString("帧 %1   ·   滚轮缩放，左拖选段，右拖平移，单击定位").arg(n):"此处没有 PCM");
            }
        }
        if(e->type()==QEvent::MouseButtonRelease && render.anchor>=0){
            auto m=static_cast<QMouseEvent*>(e);
            int left=render.anchor,right=m->x();render.anchor=render.drag=-1;plot->update();
            if(qAbs(left-right)>3){
                auto a0=frameAt(left),b0=frameAt(right);
                if(m->button()==Qt::RightButton){
                    auto first=u64(qBound<qint64>(0,qint64(begin+a0)-qint64(b0),qint64(a.pcm.frames-(end-begin))));
                    viewport(first,first+(end-begin));
                }else{
                    auto from=render.tickAt(qMin(left,right)),to=render.tickAt(qMax(left,right));
                    if(std::none_of(slice.bins.cbegin(),slice.bins.cend(),
                        [=](const Bin &bin){return bin.tick<=to && bin.until>from;})){
                        tip->setText("所拖范围没有 PCM，保留原选区");return true;
                    }
                    select(qMin(a0,b0),qMax(a0,b0)+1);
                }
            }else{
                if(m->y()<=16){
                    for(const auto &label:qAsConst(render.controlLabels))
                        if(label.first.contains(m->pos())){jump(label.second);return true;}
                    int distance=8;u64 seq=0;
                    for(const auto &o:a.controls.events()){
                        if(!o.affects(stream->fmt))continue;
                        int d=qAbs(render.x(o.tick)-right);
                        if(d<distance){distance=d;seq=o.seq;}
                    }
                    if(seq){jump(seq);return true;}
                }
                if(auto g=markAt(right)){
                    if(g->reason.startsWith("ZLP")){
                        selectHit(a.pcm.locate(stream->fmt,g->last,true));jump(g->last);
                    }else{
                        model.cursor.target=0;selectHit({});
                        tip->setText(QString("缺口 · %1 · 边界 #%2").arg(g->reason).arg(g->first));
                    }
                    return true;
                }
                auto n=model.frameAtTick(a.pcm,render.tickAt(right));
                if(n==a.pcm.frames && right==plot->width()-1 && render.highTick==slice.total.until)n=end-1;
                if(n<begin || n>=end){
                    model.cursor.target=0;selectHit({});tip->setText("此处没有可定位的 PCM");return true;
                }
                selectHit(a.pcm.locate(stream->fmt,n));jump(model.cursor.hit.data);
            }
            return true;
        }
    }catch(const Failure &e){tip->setText(e.text);}
    return false;
}
QString Wave::apply(const AudioAction &action){
    using Type=AudioAction::Type;
    using Target=AudioAction::Target;
    try{
        require(stream && complete,"请先完成音频分析并选择音频波形");
        require(!model.busy(),"请等待波形读取完成");
        const auto &a=stream->audio;
        const auto range=model.cursor.selected();
        const int n=action.value;
        switch(action.type){
        case Type::Select:select(action.range.begin,action.range.end);break;
        case Type::Viewport:viewport(action.range.begin,action.range.end);break;
        case Type::Channel:
            require(n>=0 && n<=stream->fmt.channels,"声道编号越界");
            channel->setCurrentIndex(n);break;
        case Type::Origin:origin->setCurrentIndex(n);break;
        case Type::Gain:
            require(n>=gain->minimum() && n<=gain->maximum(),"增益应在 ±60 dB 内");
            gain->setValue(n);break;
        case Type::Low:
            require(n>=floor->minimum() && n<=floor->maximum() &&
                    action.duration>=duration->minimum() && action.duration<=duration->maximum(),
                    "使用 -144 至 0 dBFS 和 1 至 60000 ms");
            floor->setValue(n);duration->setValue(action.duration);break;
        case Type::Loop:loop->setChecked(n);break;
        case Type::Scale:automatic->setChecked(n);break;
        case Type::Play:player.play(*stream,range.begin,range.end,model.cursor.channel);break;
        case Type::Pause:player.pause();break;
        case Type::Stop:player.stop();break;
        case Type::Locate:{
            const auto kind=action.target;
            if(kind==Target::Control){
                for(const auto &v:a.controls.events())
                    if(v.affects(stream->fmt) && v.seq==action.offset){jump(v.seq);return {};}
                throw Failure{"该流没有此控制请求"};
            }
            auto p=action.offset?a.pcm.locate(stream->fmt,*action.offset,kind==Target::Packet):model.cursor.hit;
            auto seq=kind==Target::Token?p.token:kind==Target::Sof?p.sof:p.data;
            if(!p.data && kind==Target::Packet){
                model.cursor.target=0;selectHit({});tip->setText("该包未映射到当前音频流");
            }
            require(seq!=0,kind==Target::Sof && p.data?"此事务没有可靠的 SOF 关联":"采样帧或包号未映射到该流");
            reveal(p);jump(seq);break;
        }
        case Type::Export:
            require(!wavPending,"正在导出音频");
            exportSelection(action.path,action.mode);break;
        }
        return {};
    }catch(const Failure &e){return e.text;}
}
void Wave::exportSelection(const QString &path,AudioAction::Export mode){
    if(wavPending || !stream || !complete || model.busy())return;
    const auto range=model.cursor.selected();
    const auto gainDb=mode==AudioAction::Export::Gain?gain->value():0;
    const bool fill=mode==AudioAction::Export::Filled;
    auto watcher=new QFutureWatcher<QJsonObject>(this);
    wavPending=true;saved={};wavError.clear();
    save->setEnabled(false);tip->setText("正在导出选区…");
    connect(watcher,&QFutureWatcher<QJsonObject>::finished,this,[this,watcher,path,source=stream,snapshot=report]{
        watcher->deleteLater();
        wavPending=false;
        save->setEnabled(!model.busy() && complete && stream && stream->audio.pcm.frames);
        if(report!=snapshot || stream!=source)return;
        const auto result=watcher->result();
        wavError=result["error"].toString();
        if(!wavError.isEmpty()){tip->setText(wavError);return;}
        saved=result;
        tip->setText(QString("已导出 %1 帧 · 削波 %2 · %3").arg(saved["frames"].toDouble())
                     .arg(saved["clipped"].toDouble()).arg(QFileInfo(path).fileName()));
    });
    // Hold the immutable report (including its temporary index files) for the full write.
    watcher->setFuture(QtConcurrent::run([snapshot=report,source=stream,path,range,gainDb,fill]{
        try{return exportWav(*source,snapshot->hz,path,range,gainDb,fill);}
        catch(const Failure &e){return QJsonObject{{"error",e.text}};}
        catch(const std::exception &e){return QJsonObject{{"error",QString::fromLocal8Bit(e.what())}};}
    }));
}
void Wave::status(QJsonObject &j)const{
    if(!stream)return;
    j["audioSelection"]=model.cursor.selected().text();
    j["audioRange"]=j.value("audioSelection");
    j["audioViewport"]=model.cursor.viewport.text();
    j["audioChannel"]=channel->currentIndex();j["audioGain"]=gain->value();
    j["audioLoop"]=loop->isChecked();j["audioPlay"]=player.state;
    j["audioScale"]=automatic->isChecked();j["audioMultiplier"]=render.multiplier;
    j["audioLow"]=QString("%1:%2").arg(floor->value()).arg(duration->value());
    j["audioOrigin"]=origin->currentIndex()?"first":"capture";
    j["audioLevels"]=levelsJson(model.cursor.selection,stream->fmt);
    j["audioViewportLevels"]=levelsJson(model.slice.total,stream->fmt);
    j["audioHit"]=model.cursor.hit.json();j["audioTarget"]=QString::number(model.cursor.target);
    j["audioPending"]=model.busy();j["audioQueryError"]=model.error;
    j["wavPending"]=wavPending;j["wavError"]=wavError;
    if(!saved.isEmpty())j["wav"]=saved;
}
}
