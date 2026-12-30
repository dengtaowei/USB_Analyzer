#pragma once
#include <QtWidgets>
#include "draft.h"

namespace scopeui {
class WindowEditor final:public QWidget {
    QSpinBox *pre,*post,*period;
    bool newTrigger=false;
    QCheckBox *only=new QCheckBox("仅统计");
    QLineEdit *width;
    QComboBox *input=new QComboBox,*output=new QComboBox;
    QCheckBox *monitor=new QCheckBox("监视指定管道");
    QSpinBox *pipeAddr,*pipeEp,*stride;
    QComboBox *pipeDir=new QComboBox;
public:
    WindowEditor();
    std::function<void()> changed;
    void begin(const uba::policy::Draft &);
    void write(uba::policy::Draft &)const;
    void enableTiming(bool on,bool defaults=false);
};

class WatchEditor final:public QFrame {
public:
    WatchEditor();
    std::function<void()> changed;
    void begin(QJsonArray);
    QJsonArray sequence();
    QComboBox *eventBox=new QComboBox;
    static QString eventLabel(int code);
private:
    QComboBox *stage=new QComboBox,*dir=new QComboBox,*combine=new QComboBox;
    QPushButton *add=new QPushButton("＋ 步骤"),*drop=new QPushButton("删末步");
    QCheckBox *consecutive=new QCheckBox("连续");
    QCheckBox *actions[2][3];
    QSpinBox *address,*endpoint,*pid,*times,*low,*high,*next,*fallback;
    QLineEdit *interval,*limit,*wait;
    struct Probe {
        QCheckBox *enabled,*invert;
        QLineEdit *mask,*value;
        QSpinBox *offset;
    } probe[2];
    QTabWidget *tabs=new QTabWidget;
    QLabel *error=new QLabel;
    int current=-1;
    bool selecting=false;
    QJsonArray steps;
    void saveStep();
    void selectStep(int index);
    void fail(const QString &msg);
};
}
