#include "session.h"
#include "transport.h"
#include <QtEndian>
#include <QFile>
#include <QDateTime>
#include <QElapsedTimer>

namespace uba {
static QByteArray command(const char *tag,u32 ms=0,u64 run=0){
    QByteArray b(tag,4); b.resize(16);
    qToLittleEndian(ms,b.data()+4);qToLittleEndian(run,b.data()+8);
    return b;
}
static u64 reply(Stream &link,const char *expected){
    auto h=link.read(16);
    require(h.startsWith(expected),"PS 响应与请求不一致");
    auto err=qFromLittleEndian<u32>(h.constData()+4);
    require(!err,QString("板端采集错误 %1，请检查 PHY 和板端状态").arg(err));
    return qFromLittleEndian<u64>(h.constData()+8);
}
static QByteArray readBlock(QFile &f) {
    auto h=f.read(64);
    require(h.size()==64,"缺少完整的 UBA 结束块");
    u32 n=qFromLittleEndian<u32>(h.constData()+32);
    require(n<=65536-64,"块长度过大");
    return h+f.read(n);
}
Session::Session(Job j): job(j),worker(&Session::work,this){}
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
QVector<Packet> Session::readPage(int i) const {
    require(i>=0 && i<marks.size(),"页码越界");
    QFile f(job.path);
    require(f.open(QIODevice::ReadOnly) && f.seek(marks[i].offset),"无法读取原始文件");
    Decoder decoder=marks[i].state;
    const auto end=i+1<marks.size()?marks[i+1].offset:f.size();
    QVector<Packet> data;
    while(f.pos()<end) decoder.block(readBlock(f),data);
    require(f.pos()==end && (i+1<marks.size() || decoder.s.last),"原始文件已变化");
    return data;
}

void Session::work(){
    const bool live=job.ms>0;
    Decoder decoder;
    bool requested=false,active=false;
    u64 run=0;
    int progress=0,displayPage=0;
    QVector<Packet> fresh;
    QString failure;
    std::unique_ptr<Stream> usb;
    auto publish=[&](bool final){
        std::lock_guard<std::mutex> lock(guard);
        if(!ready || pending.page!=displayPage) pending.rows=std::move(fresh);
        else pending.rows+=fresh;
        fresh.clear();
        pending.stats=decoder.s;pending.percent=progress;pending.page=displayPage;
        pending.stopped=requested;pending.finished=final;pending.error=failure;
        ready=true;
    };
    try {
        QFile f(live?job.path+".partial":job.path);
        if(live){
            require(!QFile::exists(job.path),"目标归档已经存在");
            usb=connectUsb();
            usb->send(command("CAP2"));
            auto caps=reply(*usb,"CAP2");
            require((caps&2)!=0,"当前 PS 固件不支持手动停止，请升级 SD 卡镜像");
            require(!job.idle || (caps&1),"当前板卡不支持 IDLE");
            require(f.open(QIODevice::WriteOnly|QIODevice::NewOnly),f.errorString());
            run=QDateTime::currentMSecsSinceEpoch();
            usb->send(command(job.idle?"REC2":"REC1",job.ms,run));
            active=true;
        } else require(f.open(QIODevice::ReadOnly),f.errorString());
        QElapsedTimer timer;timer.start();
        qint64 nextUpdate=60,deadline=job.ms+15000;
        QVector<Packet> batch;
        while(!decoder.s.last){
            QByteArray b;
            const auto pos=f.pos();
            if(live){
                if(stop && !requested) {
                    usb->send(command("STOP",0,run));
                    requested=true;
                    deadline=timer.elapsed()+15000;
                }
                require(timer.elapsed()<=deadline,"等待采集结束超时");
                auto n=reply(*usb,job.idle?"BLK2":"BLK1");
                receiving=true;
                if(!n) continue;
                require(n>=64 && n<=65536,"无效的实时块长度");
                b=usb->read(int(n));
                progress=int(qMin<qint64>(100,100*timer.elapsed()/job.ms));
            } else {
                if(stop) {requested=true;break;}
                b=readBlock(f);
                progress=int(100.0*f.pos()/qMax<qint64>(1,f.size()));
            }
            // A page starts at a verified block boundary. Keep only the token
            // context and counters needed to decode each page independently.
            auto before=decoder;
            batch.clear();
            decoder.block(b,batch);
            if(live){
                require(decoder.s.run==run && decoder.s.version==(job.idle?2:1) &&
                        decoder.s.hz==60000000,"实板归档版本或时钟不匹配");
                if(decoder.s.last) active=false;
                require(f.write(b)==b.size(),"写入失败，请检查磁盘空间");
            }
            if(marks.isEmpty() || (!batch.isEmpty() &&
               (before.s.packets-marks.last().state.s.packets>=200000 ||
                pos-marks.last().offset>=48*1024*1024))){
                marks.append({pos,before});
                if(live) {displayPage=marks.size()-1;fresh.clear();}
            }
            if(displayPage==marks.size()-1) fresh+=batch;
            if(timer.elapsed()>=nextUpdate){
                publish(false);
                nextUpdate=timer.elapsed()+75;
            }
        }
        if(live) {
            require(f.flush(),"归档刷新失败");
            f.close();
            require(f.rename(job.path),"无法完成归档，已保留 .partial");
        } else if(!requested) require(f.atEnd(),"结束标记之后仍有多余数据");
        if(!requested) progress=100;
    } catch(const Failure &e) {
        failure=e.text;
        if(active) {
            // Leave FunctionFS synchronized if the local disk or decoder failed.
            try{
                if(!requested) usb->send(command("STOP",0,run));
                QElapsedTimer wait;wait.start();
                while(wait.elapsed()<6000){
                    auto n=reply(*usb,job.idle?"BLK2":"BLK1");
                    if(!n) continue;
                    if(n<64 || n>65536 || (usb->read(int(n)).at(56)&1)) break;
                }
            }catch(const Failure &){}
        }
    } catch(const std::exception &e){failure=QString::fromLocal8Bit(e.what());}
    usb.reset();
    publish(true);
}
}
