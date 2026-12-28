#include "waveplot.h"
#include <QPainter>
#include <QWidget>

namespace scopeui {
using namespace uba;
using namespace uba::iso;
namespace {
QString db(double v,double limit){
    return v?QString::number(20*std::log10(qAbs(v)/limit),'f',2):QString("−∞");
}
QString levelText(const Level &l,double scale){
    return QString("峰值 %1 (%2)   RMS %3 (%4)   DC %5 (%6)   削波 %7")
        .arg(l.peak()).arg(db(l.peak(),scale)).arg(l.rms(),0,'f',2).arg(db(l.rms(),scale))
        .arg(l.dc(),0,'f',2).arg(db(l.dc(),scale)).arg(l.clips);
}
}
int WavePlot::x(u64 tick)const{
    return qRound((width-1)*(double(tick)-lowTick)/qMax(1.,double(highTick)-lowTick));
}
u64 WavePlot::tickAt(int pos)const{
    const int pixels=qMax(1,width-1);
    return lowTick+u64(double(qBound(0,pos,pixels))*(highTick-lowTick)/pixels);
}
void WavePlot::paint(QWidget *plot,const Stream &source,const AudioController &model){
    const auto &slice=model.slice;
    const auto &hit=model.cursor.hit;
    const auto &selection=model.cursor.selection;
    const auto [begin,end]=model.cursor.viewport;
    QPainter p(plot);p.fillRect(plot->rect(),QColor("#f5f9fc"));
    if(!end || slice.bins.isEmpty())return;
    const auto &f=source.fmt;
    auto &a=source.audio;
    int selected=model.cursor.channel;
    int lanes=selected?1:qMin(f.channels,qMax(1,(plot->height()-30)/46));
    int height=(plot->height()-32)/lanes;
    const double limit=scale(f);
    double threshold=limit*std::pow(10.,floorDb/20.);
    p.setFont(QFont(p.font().family(),9));
    QRegion lanesArea;
    for(int i=0;i<lanes;++i){
        int ch=selected?selected-1:i;
        auto &level=slice.total.levels.at(ch);
        int y=16+i*height,mid=y+(height+16)/2;
        p.setPen(QColor("#294965"));
        p.drawText(5,y+12,QString("CH %1    ").arg(ch+1)+levelText(level,limit));
        QRect lane(0,y+16,plot->width(),height-16);
        lanesArea+=lane;
        p.save();p.setClipRect(lane);
        p.setPen(QColor("#ccdce9"));p.drawLine(0,mid,plot->width(),mid);
        auto yy=[&](double v){return mid-qRound(v*multiplier*(height-19)/2/limit);};
        int start=-1;
        for(int k=0;k<=slice.bins.size();++k){
            bool low=k<slice.bins.size() && !slice.bins.at(k).mixed && slice.bins.at(k).levels.at(ch).peak()<threshold;
            if(start>=0 && (!low || slice.bins.at(k).segment!=slice.bins.at(k-1).segment ||
                           slice.bins.at(k).tick>slice.bins.at(k-1).until+hz/20000)){
                auto t=slice.bins.at(start).tick,last=slice.bins.at(k-1).until;
                if(last>=t && 1000.*(last-t)/hz>=durationMs)
                    p.fillRect(x(t),y+16,qMax(1,x(last)-x(t)),height-16,QColor("#fce8c9"));
                start=-1;
            }
            if(low && start<0)start=k;
        }
        // Paint each covered column once. A sloped line between a bucket's
        // extrema would leave holes whenever the bucket covers two pixels.
        struct Envelope {int top=INT_MAX,bottom=INT_MIN;bool zero=true;};
        QVector<Envelope> pixels(plot->width());
        const QColor signal(i%2?"#2868a1":"#007e70"),silent("#8794a8");
        const bool detail=end-begin<=u64(plot->width());
        QPoint previous;
        const Bin *prev=nullptr;
        for(const auto &b:qAsConst(slice.bins)){
            if(b.mixed){
                prev=nullptr;
                if(x(b.until)-x(b.tick)>1)continue; // coarse live preview
            }
            const auto &l=b.levels.at(ch);
            int left=x(b.tick),right=x(b.until);
            if(hit.data && b.end>hit.begin && b.begin<hit.end)
                p.fillRect(left,lane.top(),qMax(2,right-left),lane.height(),QColor("#bedbfd"));
            else if((begin!=selection.begin || end!=selection.end) &&
                    b.end>selection.begin && b.begin<selection.end)
                p.fillRect(left,lane.top(),qMax(1,right-left),lane.height(),QColor(37,141,125,30));
            int top=yy(l.maximum),bottom=yy(l.minimum);
            if(detail && b.end-b.begin==1){
                p.setPen(l.peak()?signal:silent);
                if(prev && prev->segment==b.segment && b.tick<=prev->until+hz/20000)
                    p.drawLine(previous,QPoint(left,top));
                else p.drawPoint(left,top);
                previous={left,bottom};prev=&b;
            }else{
                prev=nullptr;
                const int stop=right==plot->width()-1?plot->width():qMin(plot->width(),qMax(left+1,right));
                for(int col=qMax(0,left);col<stop;++col){
                    auto &v=pixels[col];
                    v.top=qMin(v.top,top);v.bottom=qMax(v.bottom,bottom);
                    v.zero=v.zero && !l.peak();
                }
            }
        }
        for(int col=0;col<pixels.size();++col){
            const auto &v=pixels.at(col);
            if(v.top>v.bottom)continue;
            p.setPen(v.zero?silent:signal);
            p.drawLine(col,v.top,col,v.bottom);
        }
        p.restore();
    }
    p.save();p.setClipRegion(lanesArea);
    for(auto &g:qAsConst(slice.marks)){
        int pos=x(g.tick);
        bool zero=g.reason.startsWith("ZLP");
        p.setPen(QPen(QColor("#ca4b39"),1,zero?Qt::SolidLine:Qt::DashLine));
        p.drawLine(pos,16,pos,plot->height()-15);
        if(zero)p.drawText(pos,plot->height()-18,"0");
    }
    p.restore();

    int nextLabel=0;
    for(const auto &event:a.controls.events()){
        if(!event.affects(source.fmt))continue;
        int pos=x(event.tick);
        if(pos<0 || pos>=plot->width())continue;
        p.setPen(QColor("#8547af"));
        p.save();p.setClipRegion(lanesArea);
        p.drawLine(pos,0,pos,plot->height()-15);
        p.restore();
        u64 seq=event.seq;
        const QString title="#"+QString::number(seq);
        int width=p.fontMetrics().horizontalAdvance(title)+8;
        int left=qMax(nextLabel,qMin(pos+2,plot->width()-width));
        if(left+width<=plot->width()){
            QRect box(left,0,width,16);
            p.fillRect(box,QColor("#f0e6f9"));p.drawText(box,Qt::AlignCenter,title);
            controlLabels.append({box,seq});nextLabel=box.right()+3;
        }
    }
    if(anchor>=0 && drag>=0){
        p.save();p.setClipRegion(lanesArea);
        p.fillRect(qMin(anchor,drag),0,qAbs(drag-anchor),plot->height(),QColor(42,100,192,56));
        p.restore();
    }
    p.setPen(QColor("#486684"));
    auto time=[&](u64 tick){
        return QString::number((double(tick)-(firstSample?a.pcm.total.tick:0))/hz,'f',6)+" s";
    };
    p.drawText(3,plot->height()-2,time(lowTick));
    p.drawText(plot->rect(),Qt::AlignBottom|Qt::AlignRight,time(highTick));
    if(!selected && lanes<f.channels)p.drawText(plot->rect(),Qt::AlignBottom|Qt::AlignHCenter,"选择单声道查看其余通道");
}
}
