#pragma once
#include <QtWidgets>
#include <functional>

namespace scopeui {
struct ChartView;
class Plot;
class ChartBoard final:public QWidget {
    QScrollArea *scroll=new QScrollArea;
    QGridLayout *grid=nullptr;
    QVector<QWidget*> cards;
    QVector<Plot*> plots;
    QLabel *readout=new QLabel;
    QListWidget *matches=new QListWidget;
    QString selection;
    QJsonArray ids;
    bool compare=false;
    int columns=0;
    QWidget *card(QJsonObject);
    void inspect(QString,QJsonArray,bool);
    void arrange();
    void resizeEvent(QResizeEvent *)override;
public:
    explicit ChartBoard();
    std::function<void(QJsonObject)> locate;
    void load(const ChartView &view);
    QJsonObject state()const;
};
}
