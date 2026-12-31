#pragma once
#include "agent/policyactions.h"
#include "agent/workspaceactions.h"
#include "agent/controlactions.h"
#include <QtWidgets>

namespace scopeui { struct AudioAction; }

// Explicit view ports. No decoder, archive, USB, or private window access.
struct ScopeControls {
    review::WorkspaceActions work;
    review::ControlActions control;
    review::PolicyActions policy;
    QPushButton *start,*stop,*open,*reset,*previous,*next,*toggle,*report;
    QPushButton *streams,*profile,*locate,*trigger,*stats,*bus,*traffic;
    QLineEdit *trafficQuery;
    QPushButton *trafficJump;
    QPushButton *transaction,*related;
    QComboBox *protocolMode;
    QCheckBox *protocolNak,*protocolFold;
    QPushButton *timing,*fit,*zoom;
    std::function<quint64()> plotSpan;
    std::function<int()> relatedMode;
    QTableWidget *protocolGrid;
    QPushButton *protocolBack;
    QSpinBox *protocolPage;
    std::function<bool()> protocolSearching;
    std::function<quint64()> trafficSeq;
    QComboBox *stream,*metric;
    QMap<QString,QWidget*> audioTargets;
    std::function<QString(const scopeui::AudioAction&)> audio;
    QCheckBox *warnings;
    QTableView *events;
    QComboBox *speed,*mode,*pid,*address,*endpoint;
    QSpinBox *duration;
    QCheckBox *hideSof,*hideNak,*errors,*follow;
    QLineEdit *filter;
    QTableView *packets;
    QTextBrowser *details,*bytes;
    QLabel *banner,*matchLabel;
    std::function<QJsonObject()> session;
    std::function<void(const QString&)> load;
    std::function<QString(const QString&,const QJsonArray&)> configureStreams;
    std::function<QJsonArray()> streamCandidates;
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
