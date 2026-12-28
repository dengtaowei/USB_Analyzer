#include "services.h"
#include "iso/profile.h"
#include "transport/usb/devices.h"

namespace uba {
RunAnalysis Services::createAnalysis(const QVector<iso::Format> &preset) const{
    RunAnalysis run;
    run.streams=std::make_shared<iso::Analyzer>(preset);
    run.sinks.append(run.streams);
    run.traffic=std::make_shared<Traffic>();
    run.sinks.append(run.traffic);
    for(const auto &factory:analyzers)run.sinks.append(factory());
    return run;
}
StreamReplay::StreamReplay(const Services &services,const QString &archive,
                           const QVector<iso::Format> &formats,QString path)
    :run(services.createAnalysis(formats)),
     session(std::make_shared<Session>(Job{archive},std::move(run.sinks))),
     source(std::move(path)),config(iso::profileJson(formats)){}

bool StreamReplay::take(Update &out){
    if(!session->take(out))return false;
    if(rows.isEmpty())rows=std::move(out.rows);
    else rows+=out.rows;
    if(!out.finished)return true;
    out.rows=std::move(rows);
    if(out.error.isEmpty()){
        if(out.stopped || !out.stats.last)out.error="读取已取消或归档不完整";
        else if(!out.analysisWarnings.isEmpty())out.error=out.analysisWarnings.join(" · ");
        else if(!run.streams->latest())out.error="未生成等时分析结果";
    }
    return true;
}

Services desktopServices(){
    // Compose transports and additional per-run decoders here for GUI and CLI.
    return {usb::backend(usb::nav7020),{}};
}
}
