#pragma once
#include <QtWidgets>
#include "reader.h"
#include "controlport.h"
namespace scopeui {
class EvidencePackets;
class Chart;
class ChartBoard;
class Workspace final:public QWidget {
    QStackedWidget *stack=new QStackedWidget;
    EvidencePackets *packets;
    Chart *chart;
    ChartBoard *board;
    void showCharts(bool enabled,bool published=false);
    QLabel *instrument=new QLabel,*message=new QLabel,*snapshotError=new QLabel;
    QTextBrowser *analysis=new QTextBrowser,*notes=new QTextBrowser;
    QPlainTextEdit *operations=new QPlainTextEdit,*parameters=new QPlainTextEdit;
    QProgressBar *progress=new QProgressBar;
    QPushButton *stop=new QPushButton("停止采集"),*manual=new QPushButton;
    WorkspaceReader reader;
    const WorkspaceSnapshot &state=reader.snapshot();
    ControlPort port;
    QString revision;
    void showEvent(QShowEvent *)override;
    void reload();
    void readWorkspace();
    void refresh();
    void showResult();
    void followFocus();
    void command(QString);
    void locate(QJsonObject);
public:
    QComboBox *sessions=new QComboBox,*tasks=new QComboBox,*evidence=new QComboBox;
    QCheckBox *follow=new QCheckBox("跟随 AI");
    QPushButton *charts=new QPushButton("会话图表");
    QPushButton *jump=new QPushButton("查看证据"),*original=new QPushButton("原始报文");
    explicit Workspace();
    QPushButton *back()const;
    QJsonObject describe()const;
};
}
