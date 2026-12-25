#pragma once
#include <QByteArray>
#include <QVector>
#include <QString>
#include <QIODevice>
#include <array>

namespace uba {
using u64 = quint64;
using u32 = quint32;
struct Failure { QString text; };
inline void require(bool ok, const char *msg) { if (!ok) throw Failure{QString::fromUtf8(msg)}; }
inline void require(bool ok, const QString &msg) { if (!ok) throw Failure{msg}; }
enum Pid { Ext, Out, Ack, Data0, Ping, Sof, Nyet, Data2, Split, In, Nak,
           Data1, Pre, Setup, Stall, Mdata, Lpm, Invalid, OtherExt, PidCount };
enum Check { Good, BadPid, BadLength, BadCrc5, BadCrc16 };
QString pidName(int pid);
QString hex(u64 n, int digits);
struct Packet {
    u64 seq=0, tick=0, delta=0, tokenSeq=0;
    QByteArray raw;
    int pid=Invalid, token=-1, addr=-1, ep=-1, frame=-1, speed=0;
    Check check=Good;
    bool rx=false;
    bool bad() const {return rx || check!=Good;}
    bool data() const {return pid==Data0 || pid==Data1 || pid==Data2 || pid==Mdata;}
    bool tokenPid() const {return pid==In || pid==Out || pid==Setup || pid==Ping;}
    bool handshake() const {return pid==Ack || pid==Nak || pid==Nyet || pid==Stall;}
    bool isSetup() const {return !bad() && token==Setup && pid==Data0 && raw.size()==11;}
    QString status() const;
    QString summary() const;
    QString request() const;
};
struct Stats {
    u64 run=0,hz=0,blocks=0,packets=0,filtered=0,foldedSof=0,lpmGroups=0,lost=0,
        gaps=0,errors=0,notices=0,setup=0,bytes=0,lastTick=0;
    int version=0;
    bool last=false;
    std::array<u64,PidCount> counts{};
    u64 total() const {return packets+filtered+lost;}
};
struct Decoder {
    Stats s;
    void block(const QByteArray &block, QVector<Packet> &output);
private:
    u64 next=1;
    Packet prev;
    bool unknownGap=false;
    void packet(Packet &pkt);
    void notice(int kind, u64 seq, u64 tick, const QByteArray &body);
};
void exportPcap(const QString &path, const QVector<Packet> &packets,
                const QVector<int> &visible, u64 hz);
}
