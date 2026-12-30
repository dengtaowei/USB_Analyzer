#pragma once
#include "draft.h"
#include "management.h"
#include "../control/editor.h"
#include "retentioneditor.h"
#include "watcheditor.h"

namespace scopeui {
class PolicyEditor final:public QFrame {
    using Draft=uba::policy::Draft;
    using Source=uba::policy::Source;
    RetentionEditor *filters=new RetentionEditor;
    RuleTable *data=new RuleTable(true);
    WindowEditor *window=new WindowEditor;
    QComboBox *bus=new QComboBox;
    QCheckBox *aux=new QCheckBox("附加事件（仅标记或脉冲）");
    QLabel *note=new QLabel,*summary=new QLabel;
    QStackedWidget *pages=new QStackedWidget;
    QButtonGroup *navigation=new QButtonGroup(this);
    uba::TrafficSnapshot report;
    bool loading=false,fs=false;
    QString validated,validationError;
    QHash<QByteArray,int> presetBanks;
    int presetIndex(const QString &)const;
    void refresh();
    void renderSource(bool defaults);
    Source source()const;
    void load(const Draft &,std::optional<uba::control::Record> packet={});
    Draft collect();
public:
    enum Page {Filter,Trigger,Window,Manage};
    QComboBox *presets=new QComboBox,*kind=new QComboBox;
    SetupEditor *setup=new SetupEditor;
    WatchEditor *events=new WatchEditor;
    PolicyManagement *management=new PolicyManagement;
    QPushButton *apply=new QPushButton("应用策略"),*cancel=new QPushButton("取消");
    PolicyEditor();
    void begin(const Draft &,bool fullSpeed,uba::TrafficSnapshot,std::shared_ptr<const uba::Session>,
               const uba::Stats &,std::optional<uba::control::Record> packet={});
    void release();
    void go(int);
    int page()const{return pages->currentIndex();}
    QAbstractButton *tab(int index)const{return navigation->button(index);}
    QString json();
    QString draftJson()const{return validated;}
    QString draftError()const{return validationError;}
    QString presetId(const QString &text)const;
    std::function<void(const QString &)> commit;
};
}
