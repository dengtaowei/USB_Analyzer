#include "channel.h"
#include "server.h"
#include <QCoreApplication>
#include <QLockFile>
#include <QTimer>
#include <cstdio>
#ifndef Q_OS_WIN
#include <sys/stat.h>
#endif
using namespace uba;
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
#ifndef Q_OS_WIN
    umask(0077);
#endif
    try{
        for(QString sub:{"in","out","captures","results","cache","charts"})
            require(QDir().mkpath(channel::file(sub)),"无法创建引擎工作目录");
        QLockFile lock(channel::file("engine.lock"));
        lock.setStaleLockTime(0);
        if(!lock.tryLock(0))return 2;
        engine::Server server;
        QTimer tick;
        QObject::connect(&tick,&QTimer::timeout,[&]{
            try{server.poll();}
            catch(const Failure &e){fprintf(stderr,"%s\n",qPrintable(e.text));}
        });
        tick.start(32);
        return app.exec();
    }catch(const Failure &e){fprintf(stderr,"%s\n",qPrintable(e.text));return 1;}
}
