#include "theme.h"
#include <QApplication>
#include <QFile>

namespace Theme {
namespace {
#ifdef Q_OS_LINUX
constexpr auto platformSheet=":/ui/theme/linux.qss";
constexpr auto fixed="DejaVu Sans Mono";
constexpr int spacing=6;
#else
constexpr auto platformSheet=":/ui/theme/windows.qss";
constexpr auto fixed="Consolas";
constexpr int spacing=10;
#endif

QString stylesheet(const QString &path){
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly))return {};
    return QString::fromUtf8(file.readAll());
}
}

void apply(QApplication &app){
    app.setStyle("Fusion");
    app.setStyleSheet(stylesheet(":/ui/theme/base.qss")+"\n"+stylesheet(platformSheet));
}
int toolbarSpacing(){return spacing;}
QString fixedFamily(){return fixed;}
QFont fixedFont(int size,int weight){return QFont(fixedFamily(),size,weight);}
}
