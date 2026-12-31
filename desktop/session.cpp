#include "session.h"
#include "fileerror.h"
#include "instrumentlock.h"
#include "captureclient.h"
#include <QtEndian>
#include <QFile>
#include <QDateTime>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <algorithm>

namespace uba {
static QByteArray readBlock(QFile &f) {
    auto h=f.read(64);
    require(h.size()==64,"缺少完整的 UBA 结束块");
    u32 n=qFromLittleEndian<u32>(h.constData()+32);
    require(n<=65536-64,"块长度过大");
    return h+f.read(n);
}
Session::Session(Job j,Sinks sinks,StreamFactory open):
    job(std::move(j)),observers(std::move(sinks),job.ms>0),openLink(std::move(open)),
    worker(&Session::work,this){}
Session::~Session(){
    stop=true;
    if(worker.joinable()) worker.join();
}
bool Session::take(Update &out){
    std::lock_guard<std::mutex> lock(guard);
    if(!ready) return false;
    out=std::move(pending);
    pending=Update();
    ready=false;
    return true;
}
int Session::pageFor(u64 seq) const {
    auto it=std::upper_bound(marks.cbegin(),marks.cend(),seq,
        [](u64 n,const Bookmark &m){return n<m.state.nextSequence();});
    return qMax(0,int(it-marks.cbegin())-1);
}
QVector<Packet> Session::readPage(int i,QVector<Boundary> *markers) const {
    require(i>=0 && i<marks.size(),"页码越界");
    QFile f(job.path);
    require(f.open(QIODevice::ReadOnly) && f.seek(marks[i].offset),"无法读取原始文件");
    Decoder decoder=marks[i].state;
    const auto end=i+1<marks.size()?marks[i+1].offset:f.size();
    QVector<Packet> data;
    if(markers)markers->clear();
    while(f.pos()<end) decoder.block(readBlock(f),data,markers);
    require(f.pos()==end && (i+1<marks.size() || decoder.s.last),"原始文件已变化");
    if(finalStats.watchCause && finalStats.triggerSeq)
        for(auto &p:data)if(p.seq==finalStats.triggerSeq)p.triggerRule=finalStats.triggerRule;
    return data;
}

void Session::work(){
    const bool live=job.ms>0;
    Decoder decoder;
    bool requested=false;
    int progress=0,displayPage=0;
    QVector<Packet> fresh;
    LiveTraffic traffic;
    QCryptographicHash digest(QCryptographicHash::Sha256);
    QString failure;
    InstrumentLock instrument;
    std::unique_ptr<CaptureClient> client;
    auto publish=[&](bool final){
        std::lock_guard<std::mutex> lock(guard);
        if(!ready || pending.page!=displayPage) pending.rows=std::move(fresh);
        else pending.rows+=fresh;
        fresh.clear();
        pending.traffic=traffic;
        if(final && job.digest && !live && failure.isEmpty() && !requested)
            pending.sha256=QString::fromLatin1(digest.result().toHex());
        pending.stats=decoder.s;pending.percent=progress;pending.page=displayPage;
        pending.trailingNak=marks.isEmpty()?0:marks.at(displayPage).trailingNak;
        pending.stopped=requested;pending.finished=final;pending.error=failure;
        pending.analysisWarnings=observers.errors();
        pending.analysisPeak=observers.highWater();
        ready=true;
    };
    try {
        QFile f(live?job.path+".partial":job.path);
        if(live){
            require(!QFile::exists(job.path),"目标归档已经存在 "+job.path);
            require(bool(openLink),"未配置上传通道");
            instrument.acquire();
            client=std::make_unique<CaptureClient>(openLink(),job.policy);
            traffic.firmwareCaps=client->declaredCapabilities();
            if(!f.open(QIODevice::WriteOnly|QIODevice::NewOnly))throw fileFailure(f,"无法创建采集文件");
            client->start(job.ms,QDateTime::currentMSecsSinceEpoch());
        } else if(!f.open(QIODevice::ReadOnly)){
            throw fileFailure(f,"无法打开归档");
        }
        QElapsedTimer timer;timer.start();
        qint64 nextUpdate=60,deadline=job.ms+15000,nextSnapshot=500;
        QVector<Boundary> markers;
        QVector<Packet> batch;
        while(!decoder.s.last){
            QByteArray b;
            const auto pos=f.pos();
            if(live){
                if(stop && !requested) {
                    client->stop();
                    requested=true;
                    deadline=timer.elapsed()+15000;
                }
                require(timer.elapsed()<=deadline,"等待采集结束超时");
                b=client->receive();
                receiving=true;
                if(b.isEmpty())continue;
                progress=int(qMin<qint64>(100,100*timer.elapsed()/job.ms));
            } else {
                if(stop) {requested=true;break;}
                b=readBlock(f);
                if(job.digest)digest.addData(b);
                progress=int(100.0*f.pos()/qMax<qint64>(1,f.size()));
            }
            // A page starts at a verified block boundary. Keep only the token
            // context and counters needed to decode each page independently.
            auto before=decoder;
            batch.clear();markers.clear();
            try{
                decoder.block(b,batch,&markers);
                if(live){
                    client->validate(decoder.s,markers);
                    if(f.write(b)!=b.size())throw fileFailure(f,"写入失败，请检查磁盘空间");
                    traffic.accept(batch);
                    traffic.ms=u64(timer.elapsed());
                }
            }catch(...){
                decoder=before; // never publish counters from an uncommitted block
                throw;
            }
            const bool snapshot=live && timer.elapsed()>=nextSnapshot;
            observers.submit(batch,markers,decoder.s.hz,snapshot);
            if(snapshot)nextSnapshot=timer.elapsed()+500;
            if(marks.isEmpty() || (!batch.isEmpty() &&
               (before.s.packets-marks.last().state.s.packets>=200000 ||
                pos-marks.last().offset>=48*1024*1024))){
                before.s.intervals.clear();
                before.s.recent.clear(); // Avoid retaining the last 256 plots per page.
                marks.append({pos,before});
                if(live) {displayPage=marks.size()-1;fresh.clear();}
            }
            // A page starts at a block boundary, which may bisect OUT/DATA/NAK.
            // Keep only the crossing token number, never duplicate packets.
            if(marks.size()>1){
                const auto first=marks.last().state.nextSequence();
                for(const auto &p:batch){
                    if(p.seq<first || p.seq-first>1)break;
                    const auto start=p.nakStart();
                    if(start && start<first)marks[marks.size()-2].trailingNak=start;
                }
            }
            if(displayPage==marks.size()-1) fresh+=batch;
            if(timer.elapsed()>=nextUpdate){
                publish(false);
                nextUpdate=timer.elapsed()+75;
            }
        }
        if(live) {
            if(!f.flush())throw fileFailure(f,"归档刷新失败");
            f.close();
            if(!f.rename(job.path))throw fileFailure(f,"无法完成归档，已保留");
        } else if(!requested) require(f.atEnd(),"结束标记之后仍有多余数据");
        if(!requested) progress=100;
    } catch(const Failure &e) {
        failure=e.text;
    } catch(const std::exception &e){failure=QString::fromLocal8Bit(e.what());}
    finalStats=decoder.s;
    client.reset();
    instrument.release();
    observers.finish(failure.isEmpty() && decoder.s.last);
    publish(true);
}
}
