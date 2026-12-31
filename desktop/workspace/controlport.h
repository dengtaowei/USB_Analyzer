#pragma once
#include <QPixmap>
#include <functional>

namespace scopeui {
// Explicitly separate the existing bidirectional command and screenshot
// channel from the read-only workspace snapshot adapter.
class ControlPort {
    QString receipt;
    qint64 sent=0;
public:
    bool online()const;
    void send(QString op,QString task);
    QString takeReceipt();
    void serveScreenshot(std::function<QPixmap()> grab);
};
}
