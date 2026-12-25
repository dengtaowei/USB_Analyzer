#pragma once
#include <QPainter>
#include <QVariantAnimation>
#include <QWidget>

namespace review {
class Marker final:public QWidget {
public:
    QVariantAnimation pulse;
    explicit Marker(QWidget *owner):QWidget(owner){
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
        hide();
        pulse.setStartValue(0.0);pulse.setEndValue(1.0);pulse.setDuration(850);
        connect(&pulse,&QVariantAnimation::valueChanged,this,[this]{update();});
    }
    void point(QWidget *w,QRect box){
        if(box.isEmpty())box=w->rect();
        box.moveTopLeft(w->mapTo(parentWidget(),box.topLeft()));
        setGeometry(box.adjusted(-6,-6,6,6));
        show();raise();pulse.stop();pulse.start();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor("#8b51ff"),2.5));p.setBrush(QColor(130,70,255,14));
        p.drawRoundedRect(rect().adjusted(3,3,-3,-3),7,7);
        double t=pulse.currentValue().toDouble();
        QPointF center(width()-12,12);
        p.setPen(Qt::NoPen);p.setBrush(QColor(129,73,255,int(160*(1-t))));
        p.drawEllipse(center,5+10*t,5+10*t);
        p.setBrush(QColor("#7847ef"));p.drawEllipse(center,4.,4.);
    }
};
} // namespace review
