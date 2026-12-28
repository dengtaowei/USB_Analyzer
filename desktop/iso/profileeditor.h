#pragma once
#include "profile.h"
#include "survey.h"
#include <QtWidgets>

namespace scopeui {
class ProfileEditor final:public QDialog {
public:
    ProfileEditor(const uba::iso::SurveyResult &survey,const QJsonArray &current,QWidget *parent=nullptr);
    QVector<uba::iso::Format> formats;
private:
    uba::iso::SurveyResult survey;
    QJsonArray draft;
    int row=-1;
    bool filling=false;
    int frameInterval=0;
    double initialFps=0;
    QListWidget *list=new QListWidget;
    QPushButton *add=new QPushButton("添加端点"),*remove=new QPushButton("删除端点");
    QFrame *form=new QFrame;
    QLabel *period=new QLabel,*observed=new QLabel,*recommendation=new QLabel,*error=new QLabel;
    QComboBox *kind=new QComboBox,*address=new QComboBox,*endpoint=new QComboBox,
        *direction=new QComboBox,*speed=new QComboBox,*rate=new QComboBox,*channels=new QComboBox,
        *bits=new QComboBox,*slot=new QComboBox,*encoding=new QComboBox;
    QSpinBox *interval=new QSpinBox,*packet=new QSpinBox,*transactions=new QSpinBox,
        *width=new QSpinBox,*height=new QSpinBox;
    QSpinBox *iface=new QSpinBox,*alt=new QSpinBox;
    QDoubleSpinBox *fps=new QDoubleSpinBox;
    QStackedWidget *specific=new QStackedWidget;
    void buildForm();
    void addRow();
    void select(int index);
    void refresh(int index);
    void updateTitle();
    void updateSpeed();
    void updatePeriod();
    void endpoints(int number);
    enum class Change { Endpoint, Direction, Speed, Restore };
    void suggest(Change change);
    QJsonObject fields() const;
    void saveRow();
    void importFile();
    void exportFile();
};
}
