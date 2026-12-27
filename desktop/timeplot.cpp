#include "timeplot.h"
#include <algorithm>
#include <QtConcurrent/QtConcurrentRun>
using namespace uba;
namespace {
QColor ink(int rank){
    switch(rank){
    case 5:return QColor("#bf3c45");
    case 4:return QColor("#8652b2");
    case 3:return QColor("#1873be");
    case 2:return QColor("#098272");
    default:return QColor("#ac630d");
    }
}
}
TimePlot::TimePlot(){
    setMinimumHeight(133);
    setMouseTracking(true);viewport()->setMouseTracking(true);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    debounce.setInterval(45);debounce.setSingleShot(true);
    connect(&debounce,&QTimer::timeout,this,[this]{collect();});
    connect(verticalScrollBar(),&QScrollBar::valueChanged,viewport(),qOverload<>(&QWidget::update));
}
int TimePlot::x(u64 t)const{
    return Pad+int(double(qBound(left,t,right)-left)*widthPx()/span());
}
u64 TimePlot::at(int px)const{
    return left+u64(double(qBound(0,px-Pad,widthPx()))/widthPx()*span());
}
void TimePlot::bind(TrafficSnapshot data,iso::Snapshot streams){
    if(data==report && streams==media)return;
    report=std::move(data);media=std::move(streams);
    limit=report?qMax<u64>(1,qMax(report->lastTick,report->busEnd)):1;
    a.reset();b.reset();fit();
}
void TimePlot::range(u64 center,u64 length){
    length=qBound<u64>(1,length,limit);
    left=qMin(limit-length,center>length/2?center-length/2:0);
    right=left+length;reload();
}
void TimePlot::fit(){
    a.reset();b.reset();range(limit/2,limit);
}
void TimePlot::focus(){
    if(!report || !selected.timed())return;
    range(selected.tick+selected.span/2,qMax<u64>(selected.span+selected.span/3,report->hz/10000));
}
void TimePlot::cancel(){
    debounce.stop();
    if(cancelled)cancelled->store(true);
    cancelled.reset();
}
void TimePlot::reload(){
    cancel();lanes.clear();viewport()->update();
    if(report && isVisible())debounce.start();
}
void TimePlot::collect(){
    if(!report || !isVisible())return;
    struct Output {TimeLanes lanes;QString error;};
    const auto token=cancelled=std::make_shared<std::atomic_bool>(false);
    const auto data=report;
    const auto streams=media;
    auto task=new QFutureWatcher<Output>(this);
    connect(task,&QFutureWatcher<Output>::finished,this,[this,task,token]{
        task->deleteLater();
        if(token!=cancelled || token->load())return;
        cancelled.reset();
        auto answer=task->result();
        lanes=std::move(answer.lanes);
        if(!answer.error.isEmpty() && message)message(answer.error);
        verticalScrollBar()->setRange(0,qMax(0,lanes.size()*Height+Header-viewport()->height()));
        verticalScrollBar()->setPageStep(viewport()->height()-Header);
        verticalScrollBar()->setSingleStep(Height);
        viewport()->update();
    });
    task->setFuture(QtConcurrent::run([data,streams,token,begin=left,end=right,width=widthPx()]{
        Output out;
        try{
            out.lanes=timeWindow(*data,streams.get(),begin,end,width,[&]{return token->load();});
        }catch(const Failure &e){out.error=e.text;}
        catch(const std::exception &e){out.error=QString::fromLocal8Bit(e.what());}
        return out;
    }));
}
void TimePlot::paintEvent(QPaintEvent *){
    QPainter p(viewport());auto rect=viewport()->rect();
    p.fillRect(rect,QColor("#ffffff"));
    if(!report || !report->hz)return;
    QFont f=font();f.setPixelSize(12);p.setFont(f);
    int y=Header-verticalScrollBar()->value();
    p.save();p.setClipRect(0,Header,rect.width(),rect.height()-Header);
    for(auto it=lanes.cbegin();it!=lanes.cend();++it,y+=Height){
        if(y+Height<=Header || y>=rect.height())continue;
        p.fillRect(0,y,rect.width(),Height-1,QColor("#f3f7fb"));
        p.setPen(QColor("#324e68"));p.drawText(QRect(7,y,Pad-8,Height),Qt::AlignVCenter,it->name);
        for(auto item=it->marks.cbegin();item!=it->marks.cend();++item){
            auto &m=item.value();
            auto &r=m.row;int l=Pad+item.key(),w=qMax(2,x(r.tick+r.span)-l);
            QRect bar(l,y+3,w,Height-6);
            p.fillRect(bar,ink(m.rank));
            if(w>48){
                p.setPen(Qt::white);
                p.drawText(bar.adjusted(4,0,-2,0),Qt::AlignVCenter,p.fontMetrics().elidedText(r.summary,Qt::ElideRight,w-7));
            }
        }
    }
    p.restore();
    p.fillRect(0,0,rect.width(),Header,QColor("#e6eff7"));p.setPen(QColor("#27496b"));
    p.drawText(7,18,loading()?"加载中…":"时间 / ms");
    int divisions=qBound(2,widthPx()/135,10);
    for(int i=0;i<=divisions;i++){
        int px=Pad+i*widthPx()/divisions;
        p.setPen(QColor(41,77,112,45));p.drawLine(px,Header-5,px,rect.height());
        p.setPen(QColor("#27496b"));
        auto t=QString::number(1000.*at(px)/report->hz,'f',span()<report->hz/10?6:3);
        p.drawText(i==divisions?px-p.fontMetrics().horizontalAdvance(t):px+2,18,t);
    }
    if(selected.timed() && selected.tick<=right && selected.tick+selected.span>=left){
        int l=x(selected.tick),w=qMax(2,x(selected.tick+selected.span)-l);
        p.fillRect(l,Header,w,rect.height(),QColor(43,117,224,38));
        p.setPen(QColor("#12395b"));p.drawLine(l,Header,l,rect.height());
    }
    if(a && b){
        int l=qMin(x(*a),x(*b)),w=qAbs(x(*a)-x(*b));
        p.fillRect(l,Header,w,rect.height(),QColor(225,76,24,38));
        p.setPen(QColor("#e04713"));
        p.drawLine(l,Header,l,rect.height());p.drawLine(l+w,Header,l+w,rect.height());
        auto t=" Δ "+durationText(qMax(*a,*b)-qMin(*a,*b),report->hz)+" ";
        QRect box(qMin(l,rect.width()-145),0,145,Header);
        p.fillRect(box,QColor("#ffe2cf"));p.drawText(box,Qt::AlignCenter,t);
    }
}
TimePlot::Row TimePlot::hit(QPoint pos)const{
    if(pos.x()<Pad || pos.y()<Header)return {};
    int n=(pos.y()-Header+verticalScrollBar()->value())/Height;
    if(n>=lanes.size())return {};
    auto lane=lanes.cbegin();std::advance(lane,n);
    const auto &marks=lane->marks;
    auto m=marks.upperBound(pos.x()-Pad);
    if(m==marks.cbegin())return {};
    const auto &r=(--m)->row;
    return pos.x()<=x(r.tick+r.span)+3?r:Row{};
}
void TimePlot::mousePressEvent(QMouseEvent *e){
    if(e->button()!=Qt::LeftButton || !report)return;
    down=e->pos().x();anchor=left;drag=false;
    measuring=e->modifiers()&Qt::ShiftModifier;
    if(measuring){a=at(down);b=a;viewport()->update();}
}
void TimePlot::mouseMoveEvent(QMouseEvent *e){
    if(!report)return;
    if(e->buttons()&Qt::LeftButton){
        auto px=e->pos().x();
        if(measuring){b=at(px);viewport()->update();return;}
        if(!drag && qAbs(px-down)<3)return;
        drag=true;
        double start=qBound(0.,double(anchor)+double(down-px)*span()/widthPx(),double(limit-span()));
        range(u64(start)+span()/2,span());
    }else if(message){
        auto r=hit(e->pos());
        message(r.timed()?QString("%1  #%2  %3  ·  %4").arg(r.label()).arg(r.first).arg(r.summary,durationText(r.span,report->hz)):
                           QString("t = %1 ms").arg(at(e->pos().x())*1000./report->hz,0,'f',6));
    }
}
void TimePlot::mouseReleaseEvent(QMouseEvent *e){
    if(e->button()!=Qt::LeftButton || !report)return;
    if(measuring){b=at(e->pos().x());measuring=false;viewport()->update();return;}
    if(drag)return;
    auto r=hit(e->pos());
    if(activate && r.first)activate(r.first,bool(e->modifiers()&Qt::ControlModifier));
}
void TimePlot::wheelEvent(QWheelEvent *e){
    if(!report)return;
    double z=e->angleDelta().y()>0?0.55:1.82;
    u64 len=u64(qBound(1.,span()*z,double(limit)));
    double k=qBound(0.,double(e->pos().x()-Pad)/widthPx(),1.);
    double lo=double(at(e->pos().x()))-len*k;
    range(u64(qBound(0.,lo,double(limit-len)))+len/2,len);
    e->accept();
}
void TimePlot::resizeEvent(QResizeEvent *e){QAbstractScrollArea::resizeEvent(e);reload();}
