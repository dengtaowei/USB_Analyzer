#pragma once
#include <QLockFile>
#include <QDir>
#include "failure.h"

namespace uba {
// Shared by Manual, --inspect and every engine instance, including instances
// using a different workspace. Hold through STOP and release of the USB handle.
class InstrumentLock {
    static QString path(){return QDir::home().filePath(".usb-scope-nav7020.lock");}
    QLockFile file{path()};
public:
    void release(){if(file.isLocked())file.unlock();}
    static bool busy(){
        if(!QFile::exists(path()))return false;
        InstrumentLock probe;
        probe.file.setStaleLockTime(0);
        return !probe.file.tryLock(0);
    }
    void acquire(){
        file.setStaleLockTime(0);
        require(file.tryLock(0),"无法独占采集器，请检查其他采集任务及用户目录权限");
    }
};
}
