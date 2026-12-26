#include "analysisworker.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace uba {
struct AnalysisWorker::Lane {
    struct Batch {
        QVector<Packet> packets;
        QVector<Boundary> markers;
        u64 hz;
        bool snapshot;
    };
    Analysis engine;
    int index,peak=0;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Batch> queue;
    bool closing=false,cancel=false,overflow=false,started=false;
    QStringList errors;
    std::thread thread;

    Lane(std::shared_ptr<PacketSink> sink,int id)
        :engine(Sinks{std::move(sink)},id),index(id),thread(&Lane::run,this){}
    ~Lane(){close(false);}

    void push(Batch batch){
        std::lock_guard<std::mutex> lock(mutex);
        if(closing)return;
        started=true;
        if(queue.size()>=Capacity){
            overflow=closing=cancel=true;
            queue.clear();
        }else{
            queue.push_back(std::move(batch));
            peak=qMax(peak,int(queue.size()));
        }
        wake.notify_one();
    }
    void close(bool complete){
        if(!thread.joinable())return;
        {
            std::lock_guard<std::mutex> lock(mutex);
            closing=true;
            if(!complete)cancel=true;
        }
        wake.notify_one();
        thread.join();
    }
    void run(){
        std::unique_lock<std::mutex> lock(mutex);
        for(;;){
            wake.wait(lock,[this]{return closing || !queue.empty();});
            if(cancel || queue.empty())break;
            Batch batch=std::move(queue.front());queue.pop_front();
            lock.unlock();
            engine.feed(batch.packets,batch.markers,batch.hz);
            if(batch.snapshot)engine.checkpoint();
            lock.lock();
            if(!engine.errors().isEmpty()){
                closing=cancel=true;
                queue.clear();
                break;
            }
        }
        const bool discard=cancel;
        lock.unlock();
        if(discard){if(started)engine.discard();}
        else engine.checkpoint(true);
        lock.lock();
        if(overflow)errors<<QString("分析器 %1 积压超过 %2 块，已停止分析。请回放原始归档").arg(index).arg(Capacity);
        errors+=engine.errors();
    }
};
AnalysisWorker::AnalysisWorker(Sinks sinks,bool live)
    :replay(live?Sinks{}:sinks){
    if(live)for(int i=0;i<sinks.size();++i)
        if(sinks[i])lanes.push_back(std::make_unique<Lane>(sinks[i],i+1));
}
AnalysisWorker::~AnalysisWorker(){finish(false);}
void AnalysisWorker::submit(const QVector<Packet> &p,const QVector<Boundary> &m,u64 hz,bool snapshot){
    if(finished)return;
    submitted=true;
    replay.feed(p,m,hz);
    for(auto &lane:lanes)lane->push({p,m,hz,snapshot});
}
void AnalysisWorker::finish(bool complete){
    if(finished)return;
    finished=true;
    if(complete)replay.checkpoint(true);
    else if(submitted)replay.discard();
    for(auto &lane:lanes)lane->close(complete);
}
QStringList AnalysisWorker::errors() const{
    QStringList result=replay.errors();
    for(auto &lane:lanes){
        std::lock_guard<std::mutex> lock(lane->mutex);
        result+=lane->errors;
    }
    return result;
}
int AnalysisWorker::highWater() const{
    int peak=0;
    for(auto &lane:lanes){
        std::lock_guard<std::mutex> lock(lane->mutex);
        peak=qMax(peak,lane->peak);
    }
    return peak;
}
}
