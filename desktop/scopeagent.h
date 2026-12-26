#pragma once
#include "agent.h"
#include <QtWidgets>

// Explicit view ports. No decoder, archive, USB, or private window access.
struct ScopeControls {
    QPushButton *start,*stop,*open,*reset,*previous,*next,*toggle,*report;
    QPushButton *streams,*locate,*trigger,*editor,*applyEvent,*stats,*bus;
    QComboBox *event;
    QComboBox *stream,*metric;
    QCheckBox *warnings;
    QTableView *events;
    QComboBox *speed,*mode,*presets,*pid,*address,*endpoint;
    QSpinBox *duration;
    QCheckBox *hideSof,*errors,*follow;
    QLineEdit *filter,*hardware;
    QTableView *packets;
    QTextBrowser *details,*bytes;
    QLabel *banner,*matchLabel;
    std::function<QJsonObject()> session;
    std::function<void(const QString&)> load;
    std::function<void(int)> select;
    std::function<quint64(int)> sequence;
};
class ScopeAgent final: public QObject {
public:
    ScopeAgent(QWidget *owner,const ScopeControls &controls);
private:
    void bindFilters();
    void bindNavigation();
    void bindCapture();
    QJsonObject state() const;
    ScopeControls c;
    review::Agent driver;
    QString owned;
};
