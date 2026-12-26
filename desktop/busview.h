#pragma once
#include "protocol.h"
#include <QWidget>
class QLabel;
class QTableWidget;
class BusView final: public QWidget {
    QLabel *summary;
    QTableWidget *table;
    uba::u64 shown=~uba::u64(0),pending=0,run=0;
public:
    explicit BusView(QWidget *parent=nullptr);
    void display(const uba::Stats &stats);
};
