#include "scope.h"
#include "session.h"
#include "filter.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QFile>
#include <QJsonObject>
#include <QJsonDocument>
#include <QElapsedTimer>
#include <QThread>
using namespace uba;

// Headless verification uses exactly the same session, page decoder and filter.
static int inspect(QCoreApplication &app) {
    QCommandLineParser cli;
    for (QString s:{"inspect","json","capture-ms","stop-ms","filter","export","page"})
        cli.addOption({s,s,"value"});
    cli.addOption({"idle","IDLE"});
    cli.addOption({"all-sof","show SOF"});
    cli.process(app);
    QFile result(cli.value("json"));
    if(!result.open(QIODevice::WriteOnly|QIODevice::NewOnly)) return 3;
    QJsonObject j;
    try{
        Job job{cli.value("inspect"),cli.value("capture-ms").toInt(),cli.isSet("idle")};
        require(!cli.isSet("capture-ms") || (job.ms>=100 && job.ms<=3600000),"时间超出范围");
        Filter filter;filter.hideSof=!cli.isSet("all-sof");filter.parse(cli.value("filter"));
        Session session(job);
        Update update;
        QElapsedTimer clock;clock.start();
        int batches=0;
        while(true){
            if(cli.isSet("stop-ms") && clock.elapsed()>=cli.value("stop-ms").toInt()) session.stop=true;
            if(session.take(update)) {++batches;if(update.finished) break;}
            QThread::msleep(10);
        }
        require(update.error.isEmpty(),update.error);
        auto &s=update.stats;
        j["elapsed_ms"]=double(clock.elapsed());j["stopped"]=update.stopped;
        j["batches"]=batches;j["total"]=double(s.total());j["packets"]=double(s.packets);
        j["filtered"]=double(s.filtered);j["setup"]=double(s.setup);j["lost"]=double(s.lost);
        j["gaps"]=double(s.gaps);j["errors"]=double(s.errors);j["pages"]=session.pages();
        QJsonObject pids;
        for(int i=0;i<PidCount;i++) if(s.counts[i]) pids[pidName(i)]=double(s.counts[i]);
        j["pids"]=pids;
        auto page=session.readPage(cli.value("page").toInt());
        QVector<int> visible;
        for(int i=0;i<page.size();++i) if(filter.accepts(page[i])) visible.append(i);
        j["matches"]=visible.size();
        if(cli.isSet("export")) exportPcap(cli.value("export"),page,visible,s.hz);
    }catch(const Failure&e){j["error"]=e.text;}
    result.write(QJsonDocument(j).toJson());return j.contains("error")?1:0;
}
int main(int argc,char**argv) {
    QCoreApplication::setOrganizationName("Navigator");
    QCoreApplication::setApplicationName("UsbScope");
    if(argc>1 && QByteArray(argv[1])=="--inspect"){
        QCoreApplication app(argc,argv);
        return inspect(app);
    }
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication app(argc,argv);
    return showScope(app);
}
