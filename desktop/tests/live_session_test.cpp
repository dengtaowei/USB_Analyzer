// Simulated CAP2 + RAW capture. The consumer waits until after a page change.
#include "session.h"
#include "instrumentlock.h"
#include <QElapsedTimer>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QThread>
#include <QtEndian>
#include <cstdio>

namespace {
using namespace uba;
struct Wire final:Stream {
    QByteArray pending=QByteArray::fromHex("43415032000000001200000000000000");
    int groups=0,block=0;
    u64 run=0;
    void send(const QByteArray &b)override{
        if(b.startsWith("REC1"))run=qFromLittleEndian<u64>(b.constData()+8);
    }
    QByteArray read(int len)override{
        if(!pending.isEmpty()){
            auto b=pending;pending.clear();return b;
        }
        require(len==16 && run && groups<70000,"unexpected read");
        // One HS OUT 3/1, DATA0/1 'abcd', ACK from usbana.io.blocks.
        static const auto records=QByteArray::fromHex(
            "000000000000000001000000000000000002000003000000e183e00000000000"
            "140000000000000002000000000000000002000007000000c36162636468e200"
            "280000000000000003000000000000000002000001000000d200000000000000");
        int count=qMin(680,70000-groups);
        pending=QByteArray::fromHex("5542413101004000")+QByteArray(56,0)+records.repeated(count);
        auto p=pending.data();
        auto put=[p](int i,u64 value){qToLittleEndian(value,p+i);};
        put(8,run);put(16,block++);put(24,60000000);
        qToLittleEndian(u32(96*count),p+32);
        qToLittleEndian(u32(3*count),p+36);
        put(40,groups*3+1);
        for(int j=0;j<count*3;++j){
            const u64 n=groups*3+j;
            put(64+32*j,n*20);put(72+32*j,n+1);
            if(j%3==1 && (n/3)%2)p[64+32*j+24]=char(0x4b);
        }
        groups+=count;put(48,groups*3);p[56]=groups==70000;
        u32 crc=~0u;
        for(int i=0;i<pending.size();++i)if(i<60 || i>=64){
            crc^=static_cast<unsigned char>(p[i]);
            for(int b=0;b<8;++b)crc=(crc>>1)^((crc&1)?0xedb88320u:0);
        }
        qToLittleEndian(~crc,p+60);
        QByteArray reply("BLK1",4);reply+=QByteArray(12,0);
        qToLittleEndian(u64(pending.size()),reply.data()+8);
        return reply;
    }
};
struct SlowFinish final:PacketSink {
    QSemaphore finishing,proceed;
    void accept(const Packet &,u64)override{}
    void boundary(u64,u64,int)override{}
    void finish()override{finishing.release();proceed.tryAcquire(1,5000);}
};
}

void liveSessionTests(){
    QTemporaryDir tmp;
    require(tmp.isValid(),"temporary capture");
    auto sink=std::make_shared<SlowFinish>();
    Session capture({tmp.filePath("sample.uba"),8000},{sink},[]{return std::make_unique<Wire>();});
    require(sink->finishing.tryAcquire(1,12000),"simulated capture did not reach analysis finish");
    const bool busy=InstrumentLock::busy();
    sink->proceed.release();
    require(!busy,"USB lock held during analysis finish");
    Update update;
    QElapsedTimer timeout;timeout.start();
    while(!capture.take(update) || !update.finished){
        require(timeout.elapsed()<5000,"capture final update missing");
        QThread::msleep(2);
    }
    require(update.error.isEmpty() && capture.pages()==2 && update.stats.packets==210000,"capture pages");
    require(update.traffic.firmwareCaps==0x12,"CAP2 declaration");
    u64 archived=0,visible=0;
    for(int page=0;page<capture.pages();++page)
        for(const auto &p:capture.readPage(page))archived+=qMax(0,p.payloadSize());
    for(const auto &p:update.rows)visible+=qMax(0,p.payloadSize());
    require(archived==280000 && visible<archived && update.traffic.total==archived &&
            update.traffic.bytes.value({3,1,Out})==archived,"live DATA must include superseded pages");
    std::printf("RAW 210000 packets, 2 pages, display %llu B, observed %llu B, archive %llu B, lock released\n",
                (unsigned long long)visible,(unsigned long long)update.traffic.total,(unsigned long long)archived);
}
