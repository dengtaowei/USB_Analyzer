#pragma once
#include <QtWidgets>
#include <cmath>
#include "filter.h"
#include "theme/theme.h"

namespace scopeui {
using namespace uba;
inline QString num(u64 v) {return QLocale(QLocale::English).toString(v);}
inline QString value(int n){return n>=0?QString::number(n):QStringLiteral("—");}
inline QString timeMs(u64 t,u64 hz){return QString::number(1000.*t/hz,'f',6);}
inline QColor accent(const Packet &p){
    if(p.bad() || p.pid==Stall) return QColor("#c53b49");
    if(p.pid==Setup || p.isSetup()) return QColor("#9b4ad0");
    if(p.pid==Sof || p.pid==Ext || p.pid==Lpm) return QColor("#697891");
    if(p.data()) return QColor("#007b79");
    if(p.pid==Ack) return QColor("#198351");
    if(p.handshake()) return QColor("#a1630a");
    return QColor("#2465ca");
}
class PacketTable final:public QAbstractTableModel {
public:
    QVector<Packet> packets;
    QVector<int> visible;
    Filter filter;
    u64 trailingNak=0;
    u64 hz=60000000;
    int rowCount(const QModelIndex & ={}) const override {return visible.size();}
    int columnCount(const QModelIndex & ={}) const override {return 9;}
    const Packet &row(int n) const {return packets.at(visible.at(n));}
    QVariant headerData(int section,Qt::Orientation orientation,int role) const override{
        static const QStringList labels={"包序号","时间  ms","Δ  μs","PID","地址","端点","字节","摘要","校验"};
        if(orientation==Qt::Horizontal && role==Qt::DisplayRole) return labels.value(section);
        return {};
    }
    QVariant data(const QModelIndex &i,int role) const override {
        if(!i.isValid() || i.row()>=visible.size()) return {};
        auto &p=row(i.row());
        int k=i.column();
        if(role==Qt::TextAlignmentRole) return int((k==7?Qt::AlignLeft:k<3?Qt::AlignRight:Qt::AlignHCenter)|Qt::AlignVCenter);
        if(role==Qt::ForegroundRole){
            if(p.bad()) return QColor("#b73441");
            if(k==7 && p.isSetup()) return accent(p);
            if(k==8) return QColor("#228165");
            if(k==0 || k==2) return QColor("#65758b");
        }
        if(role==Qt::FontRole && (k<3 || k==6)) return Theme::fixedFont(10);
        if(role!=Qt::DisplayRole && role!=Qt::ToolTipRole) return {};
        switch(k){
        case 0:return QString::number(p.seq);
        case 1:return timeMs(p.tick,hz);
        case 2:return p.delta?QString::number(p.delta*1e6/hz,'f',3):"—";
        case 3:return pidName(p.pid);
        case 4:return value(p.addr);
        case 5:return value(p.ep);
        case 6:return p.wireSize();
        case 7:return p.inferred?QString("推断关联 · ")+p.summary():p.summary();
        default:return p.status();
        }
    }
    void rebuild(){
        beginResetModel();visible.clear();
        for(int i=0;i<packets.size();i++) if(filter.accepts(packets,i,trailingNak)) visible.append(i);
        endResetModel();
    }
    void highlight(u64 seq,int rule){
        for(auto &p:packets)if(p.seq==seq){
            if(p.triggerRule!=rule){
                p.triggerRule=rule;
                rebuild(); // A late WATCH can add or remove a filter match.
            }
            return;
        }
    }
    void replace(QVector<Packet> items,u64 tail=0){
        trailingNak=tail;
        beginResetModel();packets=std::move(items);visible.clear();
        for(int i=0;i<packets.size();i++) if(filter.accepts(packets,i,trailingNak)) visible.append(i);
        endResetModel();
    }
    void add(const QVector<Packet>& items,u64 tail=0){
        int start=packets.size();
        packets+=items;
        trailingNak=tail;
        // A late handshake can retire up to two rows from the previous update.
        if(filter.hideNak){
            int keep=visible.size();
            while(keep && visible.at(keep-1)>=start-2 &&
                  !filter.accepts(packets,visible.at(keep-1),trailingNak))--keep;
            if(keep<visible.size()){
                beginRemoveRows({},keep,visible.size()-1);
                visible.resize(keep);endRemoveRows();
            }
        }
        QVector<int> append;
        for(int i=start;i<packets.size();i++) if(filter.accepts(packets,i,trailingNak)) append<<i;
        if(!append.isEmpty()){
            beginInsertRows({},visible.size(),visible.size()+append.size()-1);
            visible+=append;
            endInsertRows();
        }
    }
};
class Badge final:public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p,const QStyleOptionViewItem &opt,const QModelIndex&i)const override{
        auto &pkt=static_cast<const PacketTable*>(i.model())->row(i.row());
        auto c=accent(pkt);
        p->save();
        if(opt.state&QStyle::State_Selected) p->fillRect(opt.rect,QColor("#d3edff"));
        p->setRenderHint(QPainter::Antialiasing);
        auto rect=opt.rect.adjusted(6,4,-6,-4);
        auto bg=c;bg.setAlpha(26);p->setBrush(bg);p->setPen(Qt::NoPen);
        p->drawRoundedRect(rect,5,5);
        p->setFont(Theme::fixedFont(10,QFont::Bold));p->setPen(c);
        p->drawText(rect,Qt::AlignCenter,pidName(pkt.pid));
        p->restore();
    }
};

// One density bar per time bin. A click navigates to the nearest visible packet.
class Timeline final:public QWidget {
public:
    PacketTable *table;
    int selected=-1;
    std::function<void(int)> jump;
    explicit Timeline(PacketTable *t):table(t){
        setMinimumSize(210,55);setCursor(Qt::PointingHandCursor);
        setToolTip("当前页筛选后包密度 · 点击定位");
    }
    void refresh(){
        bins.fill(0);peak=1;
        if(!table->visible.isEmpty()){
            left=table->row(0).tick;
            span=qMax<u64>(1,table->row(table->rowCount()-1).tick-left);
            for(auto i:table->visible) {
                auto &count=bins[size_t((bins.size()-1)*double(table->packets[i].tick-left)/span)];
                peak=qMax(peak,++count);
            }
        }
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override{
        QPainter p(this);
        p.fillRect(rect(),QColor("#f4f8fc"));
        const int base=height()-18;
        p.setPen(QColor("#dae4ee"));
        p.drawLine(0,base,width(),base);
        for(int i=0;i<int(bins.size());i++){
            int x=i*width()/int(bins.size());
            int n=int((base-5)*std::log1p(bins[i])/std::log1p(peak));
            if(n) p.fillRect(x,base-n,qMax(1,width()/int(bins.size())-1),n,QColor("#23a6a0"));
        }
        p.setPen(QColor("#597089"));p.setFont(Theme::fixedFont(9));
        if(!table->rowCount()){p.drawText(rect(),Qt::AlignCenter,"等待数据");return;}
        p.drawText(2,height()-3,QString::number(left*1000./table->hz,'f',2)+" ms");
        p.drawText(rect().adjusted(0,0,-2,0),Qt::AlignRight|Qt::AlignBottom,
                   QString::number((left+span)*1000./table->hz,'f',2)+" ms");
        if(selected>=0 && selected<table->rowCount()){
            int x=qBound(0,int((width()-1)*double(table->row(selected).tick-left)/span),width()-1);
            p.setPen(QPen(QColor("#366fe0"),2));p.drawLine(x,1,x,base+1);
        }
    }
    void mousePressEvent(QMouseEvent *e) override{
        if(!table->rowCount())return;
        const u64 target=left+u64(double(span)*e->x()/width());
        auto &a=table->visible;
        auto it=std::lower_bound(a.begin(),a.end(),target,[this](int i,u64 t){return table->packets[i].tick<t;});
        jump(qMin(int(it-a.begin()),a.size()-1));
    }
private:
    std::array<int,100> bins{};
    int peak=1;u64 left=0,span=1;
};

} // namespace scopeui
