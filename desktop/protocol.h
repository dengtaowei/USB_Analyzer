#pragma once
#include "failure.h"
#include <QByteArray>
#include <QVector>
#include <QString>
#include <QIODevice>
#include <array>
#include <functional>
#include <bitset>

namespace uba {
using u64 = quint64;
using u32 = quint32;
enum Pid { Ext, Out, Ack, Data0, Ping, Sof, Nyet, Data2, Split, In, Nak,
           Data1, Pre, Setup, Stall, Mdata, Lpm, Invalid, OtherExt, PidCount };
enum Check { Good, BadPid, BadLength, BadCrc5, BadCrc16 };
QString pidName(int pid);
QString hex(u64 n, int digits);
struct Packet {
    u64 seq=0, tick=0, delta=0, tokenSeq=0;
    QByteArray raw;
    QByteArray suffix;
    int original=0,triggerRule=0;
    int wireSize() const {return original?original:raw.size();}
    int payloadSize() const {return data() && wireSize()>=3 ? wireSize()-3 : -1;}
    int prefixSize() const {return original ? raw.size()-1 : qMax(0,payloadSize());}
    int suffixOffset() const {return wireSize()-2-suffix.size();} // relative to PID
    int omittedPayload() const {return original ? suffixOffset()-raw.size() : 0;}
    int pid=Invalid, token=-1, addr=-1, ep=-1, frame=-1, speed=0;
    Check check=Good;
    bool rx=false,inferred=false;
    bool bad() const {return rx || check!=Good;}
    // Only a clean handshake with a decoder-linked request can hide a group.
    u64 nakStart() const {
        if(pid!=Nak || bad() || !tokenSeq)return 0;
        if(token==In || token==Ping)return seq-tokenSeq==1?tokenSeq:0;
        return token==Out && seq-tokenSeq==2?tokenSeq:0;
    }
    bool data() const {return pid==Data0 || pid==Data1 || pid==Data2 || pid==Mdata;}
    bool tokenPid() const {return pid==In || pid==Out || pid==Setup || pid==Ping;}
    bool handshake() const {return pid==Ack || pid==Nak || pid==Nyet || pid==Stall;}
    bool isSetup() const {return !bad() && token==Setup && pid==Data0 && raw.size()==11;}
    QString status() const;
    QString summary() const;
    QString request() const;
};
struct BusInterval {
    enum { Reset=1, Suspend=2, Resume=3, Blind=4 };
    enum { Open=1, Cut=2, Left=4, Estimate=8, Candidate=16 };
    int kind=0, flags=0;
    u64 first=0, last=0, qualified=0;
};
struct PollSummary {
    u32 key,pairs;
    u64 first,last;
    u32 shortest,longest;
};
struct Stats {
    std::array<u64,5> busCounts{};
    u64 busTotal=0,blindTicks=0;
    BusInterval pendingBus;
    QVector<BusInterval> intervals;
    // Observed compact and summarized traffic. Bounded independently of run length.
    std::bitset<128> inNakAddresses,pingNakAddresses;
    u64 summarizedNak=0,packedNak=0,sliced=0,omitted=0;
    u64 run=0,hz=0,blocks=0,packets=0,filtered=0,foldedSof=0,lpmGroups=0,lost=0,
        gaps=0,errors=0,notices=0,setup=0,bytes=0,lastTick=0;
    int version=0,triggerRule=0;
    unsigned speedMask=0,linkSpeed=0;
    u32 watchCause=0;
    u64 statsRows=0,statsPackets=0,skipped=0;
    bool clipped=false,hasWindow=false,hasOmit=false,hasUpdates=false;
    int monitorKey=-1,periodUf=-1;
    std::bitset<4096> unmonitored;
    QString counterInfo,lastStat,watchNote;
    struct Snapshot { u64 tick; QVector<u64> columns; };
    QVector<Snapshot> recent;
    u64 triggerSeq=0,triggerTick=0;
    bool last=false;
    std::array<u64,PidCount> counts{};
    u64 total() const {return packets+filtered+lost+statsPackets;}
};
// Boundary occurs before packet 'before', possibly at the end of the block.
struct Boundary {
    int before;
    u64 seq,tick;
    int kind;
    QByteArray body{};
    BusInterval bus{};
    QVector<PollSummary> polls{};
    u64 spanEnd=0;
    bool isMetadata()const{return kind==5;}
};
struct Decoder {
    Stats s;
    u64 nextSequence()const{return next;}
    void block(const QByteArray &block, QVector<Packet> &output, QVector<Boundary> *markers=nullptr);
private:
    u64 next=1;
    Packet prev;
    bool unknownGap=false,expectTrigger=false;
    void packet(Packet &pkt);
    void notice(Boundary &event,const QByteArray &body);
};
using PacketWriter=std::function<void(const Packet &)>;
void exportPcap(const QString &path,u64 hz,const std::function<void(const PacketWriter &)> &source);
void exportPcap(const QString &path, const QVector<Packet> &packets,
                const QVector<int> &visible, u64 hz);
}
