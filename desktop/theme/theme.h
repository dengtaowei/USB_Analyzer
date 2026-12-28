#pragma once
#include <QFont>

class QApplication;
namespace Theme {
void apply(QApplication &app);
int toolbarSpacing();
QString fixedFamily();
QFont fixedFont(int size,int weight=QFont::Normal);
}
