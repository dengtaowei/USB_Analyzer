#include "plot.h"
#include <cmath>

namespace scopeui {
namespace {
using Json=QJsonObject;
using Array=QJsonArray;
QString number(double n){return QString::number(n,'g',6);}
double tickStep(double span,int count){
    double raw=span/count,base=std::pow(10.,std::floor(std::log10(raw)));
    for(double scale:{1.,2.,2.5,5.})if(base*scale>=raw)return base*scale;
    return 10*base;
}
QString title(Json axis){
    auto unit=axis["unit"].toString();
    return axis["label"].toString()+(unit.isEmpty()?QString():"  ("+unit+")");
}
}
Plot::Plot(Json chart):spec(chart["spec"].toObject()),series(chart["series"].toArray()),
    labels(spec["x_axis"].toObject()["labels"].toArray()),histogram(spec["type"]=="histogram"){
    setMouseTracking(true);setMinimumHeight(218);
    bars=histogram || spec["type"]=="bar";
    QVector<double> xs,ys;
    for(auto v:series)for(auto p:v.toObject()["points"].toArray()){
        auto j=p.toObject();
        xs.append(j["x"].toDouble());
        if(j["y"].isDouble())ys.append(j["y"].toDouble());
    }
    for(auto v:spec["annotations"].toArray()){
        auto note=v.toObject();
        if(note.contains("y"))ys.append(note["y"].toDouble());
    }
    if(ys.isEmpty() || bars)ys.append(0);
    if(xs.isEmpty())xs.append(0);
    std::sort(xs.begin(),xs.end());
    double lo=xs.first(),hi=xs.last();
    step=hi==lo?1:hi-lo;
    for(int i=1;i<xs.size();++i)if(xs[i]>xs[i-1])step=qMin(step,xs[i]-xs[i-1]);
    if(histogram){step=spec["bin_width"].toDouble();hi+=step;}
    if(!labels.isEmpty()){lo=0;hi=labels.size()-1;step=1;}
    const auto bounds=std::minmax_element(ys.cbegin(),ys.cend());
    auto bottom=*bounds.first,top=*bounds.second;
    double pad=bars && !histogram?.55*step:hi==lo?.5:qMax(0.,(hi-lo)*.04);
    double dy=(top==bottom?qMax(1.,std::abs(top)):top-bottom)*.12;
    full=view=QRectF(lo-pad,bottom-dy,hi-lo+pad*2,top-bottom+dy*2);
}
QRectF Plot::area()const{return QRectF(70,28,width()-89,height()-76);}
QPointF Plot::screen(double x,double y)const{
    auto r=area();
    return {r.left()+(x-view.left())/view.width()*r.width(),r.bottom()-(y-view.top())/view.height()*r.height()};
}
QPointF Plot::data(QPointF p)const{
    auto r=area();
    return {view.left()+(p.x()-r.left())/r.width()*view.width(),view.top()+(r.bottom()-p.y())/r.height()*view.height()};
}
QString Plot::category(double x)const{
    return labels.isEmpty()?QString::number(x,'g',10):labels.at(qRound(x)).toString();
}
void Plot::showSeries(int i,bool show){
    if(show)hidden.remove(i);else hidden.insert(i);
    update();
}
void Plot::paintEvent(QPaintEvent *){
    QPainter p(this);
    p.fillRect(rect(),Qt::white);
    const auto r=area();
    const QColor ink("#304766"),muted("#516984"),grid("#dde7f2"),accent("#b04a35");
    p.setPen(ink);
    p.drawText(QRect(8,0,width()-16,24),Qt::AlignVCenter|Qt::AlignLeft,title(spec["y_axis"].toObject()));
    p.drawText(QRect(0,height()-23,width(),22),Qt::AlignCenter,title(spec["x_axis"].toObject()));
    const int ticks=qBound(2,int(r.height()/35),7);
    const double dy=tickStep(view.height(),ticks);
    for(int i=0;i<=ticks;++i){
        const double y=(std::ceil(view.top()/dy)+i)*dy;
        if(y>view.bottom())break;
        const double line=screen(0,y).y();
        p.setPen(grid);p.drawLine(QPointF(r.left(),line),QPointF(r.right(),line));
        p.setPen(muted);p.drawText(QRectF(0,line-10,r.left()-9,20),Qt::AlignVCenter|Qt::AlignRight,number(y));
    }
    const int cols=qMax(2,int(r.width()/100));
    auto tick=[&](double x){
        double pixel=screen(x,0).x();
        if(pixel<r.left()-1 || pixel>r.right()+1)return;
        p.drawText(QRectF(qBound(0.,pixel-46,width()-92.),r.bottom()+3,92,19),Qt::AlignCenter,
                   fontMetrics().elidedText(labels.isEmpty()?number(x):category(x),Qt::ElideRight,90));
    };
    if(!labels.isEmpty()){
        int stride=qMax(1,int(std::ceil(view.width()/(cols+1))));
        for(int i=0;i<labels.size();i+=stride)tick(i);
    }else{
        double spacing=tickStep(view.width(),cols);
        if(histogram)spacing=std::ceil(spacing/step)*step;
        else if(bars && view.width()/step<=cols+1)spacing=step;
        double origin=histogram?spec["bin_origin"].toDouble():0;
        auto start=origin+std::ceil((view.left()-origin)/spacing)*spacing;
        for(int i=0;i<=cols;++i)tick(start+i*spacing);
    }
    p.save();p.setClipRect(r);p.setRenderHint(QPainter::Antialiasing);
    if(view.top()<=0 && view.bottom()>=0){
        p.setPen(QColor("#9eb3c9"));p.drawLine(screen(view.left(),0),screen(view.right(),0));
    }
    for(auto v:spec["annotations"].toArray()){
        auto a=v.toObject();
        if(a["type"]!="region")continue;
        auto x=screen(a["x"].toDouble(),0).x(),x2=screen(a["x2"].toDouble(),0).x();
        p.fillRect(QRectF(x,r.top(),x2-x,r.height()),QColor(213,150,19,32));
        p.setPen(QColor("#906014"));p.drawText(QPointF(qMax(x,r.left())+4,r.top()+16),a["label"].toString());
    }
    hits.clear();
    for(int i=0;i<series.size();++i){
        if(hidden.contains(i))continue;
        const auto s=series.at(i).toObject();
        const auto points=s["points"].toArray();
        const QColor color(s["color"].toString());
        bool connected=false;
        QPointF previous;
        for(int k=0;k<points.size();++k){
            auto j=points.at(k).toObject();
            if(!j["y"].isDouble()){connected=false;continue;}
            auto x=j["x"].toDouble(),y=j["y"].toDouble();
            QPointF at=screen(x,y);
            QRectF box;
            p.setPen(QPen(color,2));p.setBrush(color);
            if(bars){
                double dx=r.width()*step/view.width()*(histogram?.96:.8);
                double left=at.x()-(histogram?0:dx/2)+dx*i/series.size();
                double base=screen(0,0).y();
                box=QRectF(left,qMin(at.y(),base),qMax(1.,dx/series.size()-1),qMax(2.,std::abs(at.y()-base)));
                at.setX(box.center().x());
                p.fillRect(box,color);
            }else{
                if(connected && spec["type"]=="line" && !j["break_before"].toBool())p.drawLine(previous,at);
                double radius=points.size()>70 && spec["type"]=="line"?1.3:3.5;
                p.setPen(QPen(Qt::white,1));p.drawEllipse(at,radius,radius);
                previous=at;connected=true;
            }
            if(!r.contains(at) && !r.intersects(box))continue;
            hits.append({i,k,box,at});
            if(i==selected && sample==k){
                p.setBrush(Qt::NoBrush);p.setPen(QPen(ink,2));
                if(bars)p.drawRect(box);else p.drawEllipse(at,7,7);
            }
        }
    }
    p.setBrush(Qt::NoBrush);
    for(auto v:spec["annotations"].toArray()){
        auto a=v.toObject();
        if(a["type"]=="region")continue;
        auto at=screen(a["x"].toDouble(),a["y"].toDouble());
        p.setPen(QPen(accent,1.5,Qt::DashLine));
        if(a["type"]=="threshold"){
            p.drawLine(QPointF(r.left(),at.y()),QPointF(r.right(),at.y()));
            at.setX(r.right()-fontMetrics().horizontalAdvance(a["label"].toString())-14);
        }else{
            p.setPen(QPen(accent,2));p.drawEllipse(at,7,7);
        }
        p.drawText(at+QPointF(8,-5),a["label"].toString());
    }
    if(drag==Qt::LeftButton){
        p.setPen(QPen(ink,1,Qt::DashLine));p.setBrush(QColor(44,123,208,30));
        p.drawRect(QRect(press,current).normalized());
    }
    p.restore();
}
int Plot::hit(QPoint pos)const{
    int match=-1;
    double distance=11;
    for(int i=0;i<hits.size();++i){
        auto &h=hits.at(i);
        if(h.area.contains(pos))return i;
        auto d=QLineF(pos,h.anchor).length();
        if(d<distance){distance=d;match=i;}
    }
    return match;
}
void Plot::read(int index,bool pick){
    if(index<0){inspect({}, {},false);return;}
    const auto &h=hits.at(index);
    auto s=series.at(h.series).toObject(),j=s["points"].toArray().at(h.index).toObject();
    if(pick){selected=h.series;sample=h.index;update();}
    auto x=category(j["x"].toDouble());
    if(histogram)x="["+x+", "+number(j["x2"].toDouble())+")";
    auto text=s["name"].toString()+"    "+x+" "+spec["x_axis"].toObject()["unit"].toString()
             +"    ·    "+QString::number(j["y"].toDouble(),'g',10)+" "+spec["y_axis"].toObject()["unit"].toString()
             +"    "+j["label"].toString();
    inspect(text.trimmed(),j["refs"].toArray(),pick);
}
void Plot::mousePressEvent(QMouseEvent *e){
    if(!area().contains(e->pos()))return;
    press=current=e->pos();drag=e->button();
    if(drag==Qt::RightButton)setCursor(Qt::ClosedHandCursor);
}
void Plot::mouseMoveEvent(QMouseEvent *e){
    if(drag==Qt::RightButton){
        view.translate(data(current)-data(e->pos()));
    }else if(drag==Qt::NoButton){
        auto i=hit(e->pos());read(i,false);
        setCursor(i>=0?Qt::PointingHandCursor:Qt::CrossCursor);
        return;
    }
    current=e->pos();update();
}
void Plot::mouseReleaseEvent(QMouseEvent *e){
    auto last=drag;
    drag=Qt::NoButton;unsetCursor();update();
    if(last!=Qt::LeftButton)return;
    auto box=QRectF(press,e->pos()).normalized().intersected(area());
    if(box.width()>7 && box.height()>7){
        auto zoom=QRectF(data(box.bottomLeft()),data(box.topRight()));
        if(zoom.width()>full.width()*1e-8 && zoom.height()>full.height()*1e-8)view=zoom;
    }else if((press-e->pos()).manhattanLength()<7)read(hit(e->pos()),true);
}
void Plot::leaveEvent(QEvent *){inspect({}, {},false);}
Json Plot::state()const{
    auto pos=mapTo(window(),area().topLeft().toPoint());
    Array off;
    for(int i=0;i<series.size();++i)if(hidden.contains(i))off.append(i);
    return {{"selectedSeries",selected},{"selectedPoint",sample},{"hidden",off},
        {"viewport",Array{view.left(),view.top(),view.width(),view.height()}},
        {"bounds",Array{pos.x(),pos.y(),area().width(),area().height()}}};
}
}
