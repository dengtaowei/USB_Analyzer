#pragma once
#include "audition.h"
#include "audioaction.h"
#include "waveplot.h"
#include <QtWidgets>

namespace scopeui {
class Wave final:public QWidget {
public:
    explicit Wave(QWidget *parent);
    void showStream(uba::iso::Snapshot report,int index,bool complete);
    void highlight(uba::u64 seq);
    void status(QJsonObject &o)const;
    QString apply(const AudioAction &action);
    QMap<QString,QWidget*> targets;
    std::function<void(uba::u64)> locate;
    void stop(){player.stop();}
private:
    using Tick=uba::u64;
    uba::iso::Snapshot report;
    const uba::iso::Stream *stream=nullptr;
    AudioController model;
    QJsonObject saved;
    QString wavError;
    bool wavPending=false;
    WavePlot render;
    Tick pendingHighlight=0;
    int columns=0;
    bool complete=false;
    Audition player;
    QWidget *plot=new QWidget;
    QComboBox *channel=new QComboBox,*origin=new QComboBox,*exportMode=new QComboBox;
    QSpinBox *gain=new QSpinBox,*floor=new QSpinBox,*duration=new QSpinBox;
    QCheckBox *automatic=new QCheckBox("自动缩放"),*loop=new QCheckBox("循环");
    QLabel *summary=new QLabel,*tip=new QLabel;
    QPushButton *play=new QPushButton("试听"),*save=new QPushButton("导出 WAV");
    QPushButton *data=new QPushButton("DATA"),*token=new QPushButton("令牌"),*sof=new QPushButton("SOF");
    void exportSelection(const QString &path,AudioAction::Export mode);
    void select(Tick first,Tick last);
    void viewport(Tick first,Tick last,bool updateSelection=false);
    void reveal(const uba::iso::Hit &p);
    void selectHit(const uba::iso::Hit &p);
    void viewportReady(bool selected);
    void refresh();
    void paint();
    void jump(Tick seq);
    Tick frameAt(int x)const;
    const uba::iso::Gap *markAt(int x)const;
    bool eventFilter(QObject *,QEvent *) override;
    void hideEvent(QHideEvent *) override;
};
}
