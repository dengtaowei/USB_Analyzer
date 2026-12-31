#include "analysis.h"
#include <exception>

namespace uba {
template<class F> void Analysis::deliver(F callback){
    for(int i=0;i<sinks.size();++i){
        auto &sink=sinks[i];
        if(!sink)continue;
        QString reason;
        try{callback(*sink);continue;}
        catch(const Failure &e){reason=e.text;}
        catch(const std::exception &e){reason=QString::fromLocal8Bit(e.what());}
        catch(...){reason="未知错误";}
        warnings.append(QString("分析器 %1 已停用 · %2").arg(base+i).arg(reason));
        sink->failed();
        sink.reset(); // Keep recording and feeding independent observers.
    }
}
void dispatchBatch(PacketSink &sink,const QVector<Packet> &packets,
                   const QVector<Boundary> &markers,u64 hz){
    int i=0;
    for(const auto &m:markers){
        while(i<m.before)sink.accept(packets[i++],hz);
        if(m.bus.kind)sink.busInterval(m.bus);
        if(m.isMetadata())sink.metadata(m.seq,m.tick,m.body);
        else{
            sink.boundary(m.seq,m.tick,m.kind);
            for(const auto &row:m.polls)sink.polling(row,hz);
        }
    }
    while(i<packets.size())sink.accept(packets[i++],hz);
}
void Analysis::feed(const QVector<Packet> &packets,const QVector<Boundary> &markers,u64 hz){
    deliver([&](PacketSink &sink){dispatchBatch(sink,packets,markers,hz);});
}
void Analysis::discard() noexcept{
    for(auto &sink:sinks)if(sink)sink->failed();
}
void Analysis::checkpoint(bool final){
    deliver([&](PacketSink &sink){
        if(final)sink.finish();
        sink.checkpoint();
    });
}
}
