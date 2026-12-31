#pragma once
#include <QtWidgets>
#include <functional>

namespace scopeui {
// All coordinates are data-space values except for the hit rectangles. A
// packet view can temporarily cover a plot without recreating this state.
class Plot final:public QWidget {
    struct Hit {int series,index; QRectF area; QPointF anchor;};
    QJsonObject spec;
    QJsonArray series,labels;
    QVector<Hit> hits;
    QSet<int> hidden;
    QRectF full,view;
    double step=1;
    int selected=-1,sample=-1;
    QPoint press,current;
    Qt::MouseButton drag=Qt::NoButton;
    bool bars,histogram;
    QRectF area()const;
    QPointF screen(double x,double y)const;
    QPointF data(QPointF pixel)const;
    QString category(double x)const;
    int hit(QPoint)const;
    void read(int index,bool pick);
    void paintEvent(QPaintEvent *)override;
    void mousePressEvent(QMouseEvent *)override;
    void mouseMoveEvent(QMouseEvent *)override;
    void mouseReleaseEvent(QMouseEvent *)override;
    void leaveEvent(QEvent *)override;
public:
    explicit Plot(QJsonObject chart);
    std::function<void(QString,QJsonArray,bool)> inspect;
    void showSeries(int,bool);
    void reset(){view=full;update();}
    QJsonObject state()const;
};
}
