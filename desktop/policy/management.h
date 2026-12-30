#pragma once
#include "../session.h"
#include <QtWidgets>

namespace scopeui {
class PolicyManagement final:public QWidget {
    QPlainTextEdit *json=new QPlainTextEdit;
    QPushButton *copy,*save;
    QString text;
    QJsonObject outcome;
    std::shared_ptr<const uba::Session> archive;
    uba::Stats stats;
    std::shared_ptr<std::atomic<bool>> cancel;
    void runPreview();
    void loadText(const QString &);
    void invalidate();
public:
    PolicyManagement();
    ~PolicyManagement() override;
    QPushButton *preview=new QPushButton("RAW 预演");
    QLabel *estimate=new QLabel;
    std::function<void(const QString &)> load;
    void bind(std::shared_ptr<const uba::Session>,const uba::Stats &);
    QJsonObject result()const{return outcome;}
    void updatePolicy(const QString &);
};
}
