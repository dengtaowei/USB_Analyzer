#include "scope.h"
#include "preview.h"
#include "hardware.h"
#include "iso/profile.h"
#include "iso/wav.h"
#include <QJsonArray>
#include "services.h"
#include "filter.h"
#include "protocolquery.h"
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
    for (QString s:{"inspect","json","wav","stream","audio-range","gain-db","speed","capture-ms","stop-ms","filter","export","page","streams","hardware","control","setup-pattern"})
        cli.addOption({s,s,"value"});
    cli.addOption({"preview-policy","estimate FILTER packet records on a RAW archive"});
    cli.addOption({"all-sof","show SOF"});
    cli.addOption({"hide-nak","hide complete NAK transactions"});
    cli.addOption({"protocol-page","protocol index page (zero based)","page","0"});
    cli.addOption({"query","whole-capture protocol query","expression"});
    cli.addOption({"fold-nak","fold consecutive NAK transactions in query results"});
    cli.addOption({"fill-silence","insert only known missing service durations"});
    cli.process(app);
    QFile result(cli.value("json"));
    if(!result.open(QIODevice::WriteOnly|QIODevice::NewOnly)) return 3;
    QJsonObject j;
    try{
        Job job{cli.value("inspect"),cli.value("capture-ms").toInt()};
        QVector<iso::Format> preset;
        if(cli.isSet("streams")) preset=iso::readProfile(cli.value("streams"));
        if(cli.isSet("hardware")){
            QFile spec(cli.value("hardware"));
            require(spec.open(QIODevice::ReadOnly) && spec.size()<=65536,"无法读取硬件策略");
            job.policy=CapturePolicy::fromJson(QString::fromUtf8(spec.readAll()));
            j["hardware"]=QString::fromLatin1(job.policy.registers().toHex());
        }
        if(cli.isSet("speed")){
            const auto speed=cli.value("speed").toLower();
            require(cli.isSet("capture-ms") && (speed=="fs" || speed=="hs"),"实时采集速率应为 fs 或 hs");
            job.policy.setFullSpeed(speed=="fs");
        }
        require(!cli.isSet("capture-ms") || (job.ms>=100 && job.ms<=job.policy.maxMs()),"时间超出范围");
        require(!cli.isSet("preview-policy") || (cli.isSet("hardware") && !cli.isSet("capture-ms")),"预演只适用于离线 RAW 文件并需要 --hardware");
        Filter filter;filter.hideSof=!cli.isSet("all-sof");filter.hideNak=cli.isSet("hide-nak");filter.parse(cli.value("filter"));
        auto services=desktopServices();
        auto run=services.createAnalysis(preset);
        Session session(job,std::move(run.sinks),services.backend.opener());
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
        if(cli.isSet("preview-policy"))j["preview"]=previewPolicy(session,s,job.policy);
        if(s.speedMask)j["speed"]=s.speedMask==2?"fs":s.speedMask==4?"hs":"mixed/unknown";
        j["busEvents"]=double(s.busTotal);
        j["blindTicks"]=double(s.blindTicks);
        QJsonArray intervals;
        for(const auto &row:s.intervals)
            intervals.append(QJsonObject{{"kind",row.kind},{"flags",row.flags},
                {"start",double(row.first)},{"end",double(row.last)},{"ticks",double(row.last-row.first)}});
        j["busIntervals"]=intervals;
        if(s.triggerRule){
            j["triggerRule"]=s.triggerRule;j["triggerSeq"]=double(s.triggerSeq);
            j["triggerTick"]=double(s.triggerTick);
        }
        if(s.watchCause)j["watchCause"]=int(s.watchCause);
        j["statsRows"]=double(s.statsRows);j["statsPackets"]=double(s.statsPackets);
        j["skipped"]=double(s.skipped);j["clipped"]=s.clipped;
        j["sliced"]=double(s.sliced);j["summarizedNak"]=double(s.summarizedNak);j["packedNak"]=double(s.packedNak);j["omitted"]=double(s.omitted);
        j["elapsed_ms"]=double(clock.elapsed());j["stopped"]=update.stopped;
        j["analysis_peak_blocks"]=update.analysisPeak;
        j["batches"]=batches;j["total"]=double(s.total());j["packets"]=double(s.packets);
        j["filtered"]=double(s.filtered);j["setup"]=double(s.setup);j["lost"]=double(s.lost);
        j["gaps"]=double(s.gaps);j["errors"]=double(s.errors);j["pages"]=session.pages();
        QJsonObject pids;
        for(int i=0;i<PidCount;i++) if(s.counts[i]) pids[pidName(i)]=double(s.counts[i]);
        j["pids"]=pids;
        if(!update.analysisWarnings.isEmpty())
            j["analysis_warnings"]=QJsonArray::fromStringList(update.analysisWarnings);
        auto isoReport=run.streams->latest();
        if(isoReport)j["iso"]=isoReport->json();
        if(cli.isSet("wav")){
            const int index=cli.isSet("stream")?cli.value("stream").toInt()-1:0;
            require(isoReport && index>=0 && index<isoReport->streams.size(),"无效的等时流编号");
            const auto &stream=isoReport->streams.at(index);
            const auto range=iso::FrameRange::parse(cli.isSet("audio-range")?cli.value("audio-range"):"all",
                                                    stream.audio.pcm.frames);
            bool validGain=false;
            double gain=cli.value("gain-db").toDouble(&validGain);
            require(!cli.isSet("gain-db") || validGain,"无效的增益");
            j["wav"]=iso::exportWav(stream,isoReport->hz,cli.value("wav"),range,gain,cli.isSet("fill-silence"));
        }
        bool valid=false;
        auto index=cli.value("protocol-page").toUInt(&valid);
        require(valid,"无效协议页码");
        if(auto report=run.traffic->latest())j["traffic"]=report->json(index);
        if(cli.isSet("control") || cli.isSet("setup-pattern")){
            auto report=run.traffic->latest();
            require(bool(report),"协议分析索引不可用");
            if(cli.isSet("control"))j["control"]=control::detail(*report,cli.value("control").toULongLong()).json();
            if(cli.isSet("setup-pattern")){
                const auto pattern=control::Pattern::parse(cli.value("setup-pattern"));
                const auto hits=control::matches(*report,pattern);
                QJsonArray rows;
                for(auto seq:hits)rows.append(double(seq));
                j["setupHits"]=rows;
            }
        }
        if(cli.isSet("query") || cli.isSet("fold-nak")){
            auto report=run.traffic->latest();
            require(bool(report),"协议分析索引不可用");
            QJsonArray rows;
            u64 count=0;
            query(*report,run.streams->latest().get(),&session,{cli.value("query"),cli.isSet("fold-nak")},
                  [&](const Observation &r){if(count++/256==index)rows.append(r.json(report->hz));});
            j["query"]=QJsonObject{{"count",double(count)},{"page",int(index)},{"rows",rows}};
        }
        auto page=session.readPage(cli.value("page").toInt());
        QVector<int> visible;
        const auto tail=session.trailingNak(cli.value("page").toInt());
        for(int i=0;i<page.size();++i) if(filter.accepts(page,i,tail)) visible.append(i);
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
