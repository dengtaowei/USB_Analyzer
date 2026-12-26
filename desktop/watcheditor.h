#pragma once
#include <QtWidgets>

// Edit a private draft until the shared compiler accepts the complete policy.
class WatchEditor final : public QFrame {
public:
    WatchEditor();
    void begin(const QString &source);
    std::function<void(QString)> commit;
    QPushButton *apply=new QPushButton("应用策略");
    QComboBox *eventBox=new QComboBox;
    static QString eventLabel(int code);
private:
    QComboBox *stage=new QComboBox,*dir=new QComboBox,*combine=new QComboBox;
    QComboBox *input=new QComboBox,*output=new QComboBox;
    QPushButton *add=new QPushButton("＋ 步骤"),*drop=new QPushButton("删末步");
    QCheckBox *consecutive=new QCheckBox("连续"),*only=new QCheckBox("仅统计");
    QCheckBox *actions[2][3];
    QSpinBox *address,*endpoint,*pid,*times,*low,*high,*next,*fallback,*pre,*post,*period;
    QCheckBox *monitor=new QCheckBox("监视指定管道");
    QSpinBox *pipeAddr,*pipeEp,*stride;
    QComboBox *pipeDir=new QComboBox;
    QLineEdit *interval,*limit,*wait,*width;
    struct Probe {
        QCheckBox *enabled,*invert;
        QLineEdit *mask,*value;
        QSpinBox *offset;
    } probe[2];
    QTabWidget *tabs=new QTabWidget;
    QLabel *error=new QLabel;
    int current=-1;
    QJsonObject source;
    QJsonArray steps;
    void saveStep();
    void selectStep(int index);
    QString policy();
    void fail(const QString &msg);
};
