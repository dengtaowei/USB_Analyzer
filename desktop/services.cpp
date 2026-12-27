#include "services.h"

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
Services desktopServices(){
    // Compose transports and additional per-run decoders here for GUI and CLI.
    return {{"NAV7020",deviceCount,connectUsb},{}};
}
}
