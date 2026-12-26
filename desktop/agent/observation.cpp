#include "observation.h"
#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QAbstractButton>
#include <QLineEdit>
#include <QLabel>
#include <QComboBox>
#include <QSpinBox>
#include <QStyle>

namespace review {
QByteArray Observation::png() const {
    QByteArray data;
    QBuffer out(&data);
    if (out.open(QIODevice::WriteOnly) && frame.save(&out,"PNG")) return data;
    return {};
}

static QJsonObject inspect(QWidget *root,QWidget *w) {
    const QRect area(w->mapTo(root,QPoint()),w->size());
    auto *hit=root->childAt(area.center());
    const bool visible=w->isVisibleTo(root) && !area.isEmpty();
    QJsonObject obj{
        {"enabled",w->isEnabled()},{"visible",visible},
        {"hit",visible && hit && (hit==w || w->isAncestorOf(hit))},
        {"class",w->metaObject()->className()},
        {"bounds",QJsonArray{area.x(),area.y(),area.width(),area.height()}},
        {"clipped",!root->rect().contains(area) || !w->visibleRegion().contains(w->rect().center())}
    };
    if(auto button=qobject_cast<QAbstractButton*>(w)){
        obj["text"]=button->text();
        if(button->isCheckable())obj["checked"]=button->isChecked();
    }else if(auto editor=qobject_cast<QLineEdit*>(w)) obj["text"]=editor->text();
    else if(auto combo=qobject_cast<QComboBox*>(w)) obj["text"]=combo->currentText();
    else if(auto spin=qobject_cast<QSpinBox*>(w)) obj["value"]=spin->value();
    else if(auto label=qobject_cast<QLabel*>(w)) obj["text"]=label->text();
    return obj;
}
Observation observe(QWidget *window,const Controls &controls,const QJsonObject &state) {
    Observation result;
    result.state=state;
    result.frame=window->grab().toImage().convertToFormat(QImage::Format_RGB32);
    for(auto it=controls.cbegin();it!=controls.cend();++it)
        if(it.value())result.controls[it.key()]=inspect(window,it.value());
    return result;
}
static QString show(const QJsonValue &v){
    auto bytes=QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(bytes.mid(1,bytes.size()-2)).left(100);
}
QStringList mismatches(const QJsonObject &actual,const QJsonObject &expected){
    QStringList errors;
    for(auto it=expected.begin();it!=expected.end();++it){
        if(!actual.contains(it.key()) || actual.value(it.key())!=it.value())
            errors<<QString("%1 预期 %2，实际 %3").arg(it.key(),show(it.value()),show(actual.value(it.key())));
    }
    return errors;
}
static QRect pixels(const Observation &obs,const QJsonObject &control){
    auto a=control["bounds"].toArray();
    if(a.size()!=4)return {};
    const double ratio=obs.frame.devicePixelRatio();
    return QRect(qRound(a[0].toInt()*ratio),qRound(a[1].toInt()*ratio),
                 qRound(a[2].toInt()*ratio),qRound(a[3].toInt()*ratio)).intersected(obs.frame.rect());
}
static int difference(const Observation &a,const Observation &b,const QRect &before,const QRect &after){
    const bool comparable=!after.isEmpty() && after.size()==before.size();
    int changed=0;
    if(comparable){
        for(int y=0;y<after.height();++y) {
            auto x1=reinterpret_cast<const QRgb*>(a.frame.constScanLine(before.y()+y))+before.x();
            auto x2=reinterpret_cast<const QRgb*>(b.frame.constScanLine(after.y()+y))+after.x();
            for(int x=0;x<after.width();++x) changed+=x1[x]!=x2[x];
        }
    }
    return comparable?changed:-1;
}
QJsonObject compare(const Observation &a,const Observation &b,const QString &target,
                    bool mustChange,QStringList &failures){
    auto ctrl=b.controls.value(target).toObject();
    auto pre=a.controls.value(target).toObject();
    QRect after=pixels(b,ctrl),before=pixels(a,pre);
    const int changed=difference(a,b,before,after);
    const bool comparable=changed>=0;
    QJsonObject regions;
    for(auto it=b.controls.begin();it!=b.controls.end();++it){
        auto first=pixels(a,a.controls.value(it.key()).toObject());
        auto last=pixels(b,it.value().toObject());
        regions[it.key()]=difference(a,b,first,last);
    }
    if(a.frame.isNull() || b.frame.isNull())failures<<"窗口抓图失败";
    if(!target.isEmpty()){
        if(!ctrl["visible"].toBool() || ctrl["clipped"].toBool() || !ctrl["hit"].toBool())
            failures<<"目标控件不可见或中心被遮挡";
        if(mustChange && comparable && !changed)failures<<"状态应变化但控件画面未改变";
    }
    auto visible=[&](QString key){
        return a.controls[key].toObject()["visible"].toBool() && b.controls[key].toObject()["visible"].toBool();
    };
    if(visible("matches") && a.state.value("matches")!=b.state.value("matches") && regions["matches"].toInt(-1)==0)
        failures<<"匹配数变化但列表计数没有刷新";
    if(visible("details") && a.state.value("seq")!=b.state.value("seq") && regions["details"].toInt(-1)==0)
        failures<<"选中包序号变化但详情没有刷新";
    QJsonArray diff;
    for(auto it=b.state.begin();it!=b.state.end();++it)
        if(it.value()!=a.state.value(it.key()))diff.append(it.key());
    return {{"target",target},{"required",mustChange},{"comparable",comparable},
            {"changedPixels",comparable?changed:-1},{"geometryChanged",after!=before},
            {"regions",regions},{"changedFields",diff},{"width",b.frame.width()},{"height",b.frame.height()}};
}
}
