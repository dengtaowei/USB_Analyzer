#pragma once
#include "protocolquery.h"
#include <QtWidgets>

class TimePlot final:public QAbstractScrollArea {
    using u64=uba::u64;
    using Row=uba::Observation;
    uba::TimeLanes lanes;
    std::shared_ptr<std::atomic_bool> cancelled;
    uba::TrafficSnapshot report;
    uba::iso::Snapshot media;
    Row selected;
    QTimer debounce;
    u64 left=0,right=1,limit=1,anchor=0;
    int down=0;
    bool measuring=false,drag=false;
    std::optional<u64> a,b;
    static constexpr int Header=26,Height=26,Pad=115;
    int widthPx()const{return qMax(1,viewport()->width()-Pad-10);}
    int x(u64 tick)const;
    u64 at(int px)const;
    void range(u64 center,u64 span);
    void reload();
    void collect();
    void cancel();
    Row hit(QPoint pos)const;
    void paintEvent(QPaintEvent *)override;
    void mousePressEvent(QMouseEvent *)override;
    void mouseReleaseEvent(QMouseEvent *)override;
    void mouseMoveEvent(QMouseEvent *)override;
    void wheelEvent(QWheelEvent *)override;
    void resizeEvent(QResizeEvent *)override;
    void hideEvent(QHideEvent *)override{cancel();}
    void showEvent(QShowEvent *)override{reload();}
public:
    TimePlot();
    ~TimePlot()override{cancel();}
    void bind(uba::TrafficSnapshot,uba::iso::Snapshot);
    void highlight(Row row){selected=std::move(row);viewport()->update();}
    void fit();
    void focus();
    bool loading()const{return debounce.isActive() || bool(cancelled);}
    u64 span()const{return right-left;}
    std::function<void(u64,bool)> activate;
    std::function<void(QString)> message;
};
