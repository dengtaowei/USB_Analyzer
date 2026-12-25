#include "protocol.h"
#include <QtEndian>
#include <QSaveFile>
#include <QDataStream>

namespace uba {
using byte=unsigned char;
static quint16 r16(const char*p) { return qFromLittleEndian<quint16>(p); }
static u32 r32(const char*p) { return qFromLittleEndian<u32>(p); }
static u64 r64(const char*p) { return qFromLittleEndian<u64>(p); }
QString hex(u64 n,int digits) {return QString::number(n,16).toUpper().rightJustified(digits,'0');}
QString pidName(int n) {
    static const auto names=QStringLiteral("EXT OUT ACK DATA0 PING SOF NYET DATA2 SPLIT IN NAK DATA1 PRE/ERR SETUP STALL MDATA LPM BAD_PID SUBPID").split(' ');
    return names.value(n);
}
QString Packet::status() const {
    static const char* labels[]={"OK","PID","长度","CRC5","CRC16"};
    return rx ? (check==Good ? "RX" : QString("RX · ")+labels[check]) : QString(labels[check]);
}
QString Packet::request() const {
    if (!isSetup()) return {};
    static const char* names[]={"GET_STATUS","CLEAR_FEATURE","","SET_FEATURE","","SET_ADDRESS",
        "GET_DESCRIPTOR","SET_DESCRIPTOR","GET_CONFIGURATION","SET_CONFIGURATION",
        "GET_INTERFACE","SET_INTERFACE","SYNCH_FRAME"};
    int req=byte(raw[2]);
    if (!(raw[1]&0x60) && req<13 && *names[req]) return names[req];
    return QString("REQUEST 0x%1").arg(hex(req,2));
}
QString Packet::summary() const {
    if (bad()) return "异常  ·  "+status();
    if (isSetup()) return request()+QString("   wValue 0x%1   %2 B").arg(hex(r16(raw.constData()+3),4)).arg(r16(raw.constData()+7));
    if (pid==Sof) return QString("帧号 %1").arg(frame);
    if (pid==Lpm) return "链路电源管理";
    if (pid==Ext) return "扩展令牌";
    if (data()) {
        if (raw.size()==3) return "零长度数据包  ZLP";
        if (token==Out && ep>0 && raw.size()==34 && raw.mid(1,4)=="USBC")
            return "BOT  ·  CBW   SCSI 0x"+hex(byte(raw[16]),2);
        if (token==In && ep>0 && raw.size()==16 && raw.mid(1,4)=="USBS") return "BOT  ·  CSW";
        return QString("%1 B    %2%3").arg(raw.size()-3).arg(QString(raw.mid(1,qMin(10,raw.size()-3)).toHex(' ')).toUpper(),raw.size()>13?" …":"");
    }
    if (tokenPid()) return QString("设备 %1   →   EP %2").arg(addr).arg(ep);
    if (token>=0) return pidName(token)+"   ·   #"+QString::number(tokenSeq);
    return QString(raw.toHex(' ')).left(38).toUpper();
}

static u32 crc32(const QByteArray &block) {
    static const auto table=[]{
        std::array<u32,256> t{};
        for (u32 n=0;n<256;n++) {
            u32 v=n;
            for(int j=0;j<8;j++) v=(v>>1)^((v&1)?0xedb88320u:0);
            t[n]=v;
        }
        return t;
    }();
    u32 v=~0u;
    auto feed=[&](int i){v=(v>>8)^table[(v^byte(block.at(i)))&255];};
    for(int i=0;i<60;i++) feed(i);
    for(int i=64;i<block.size();i++) feed(i);
    return ~v;
}

static void decode(Packet &p,bool ext) {
    const char *b=p.raw.constData();
    int id=byte(*b), n=p.raw.size();
    if ((id>>4)!=((id&15)^15)) {p.check=BadPid;return;}
    p.pid=ext ? ((id&15)==3 ? Lpm : OtherExt) : (id&15);
    if (ext || p.tokenPid() || p.pid==Ext || p.pid==Split || p.pid==Sof) {
        int bits=p.pid==Split?19:11;
        if (n!=(bits==19?4:3)) {p.check=BadLength;return;}
        int val=r16(b+1)+(n==4?(byte(b[3])<<16):0);
        int crc=31;
        for(int i=0;i<bits;i++) crc=(crc>>1)^(((crc^(val>>i))&1)?0x14:0);
        if ((crc^31)!=(val>>bits)) {p.check=BadCrc5;return;}
        if (p.rx) return;
        if (p.pid==Sof) p.frame=val&2047;
        if (p.tokenPid()) {
            p.addr=val&127; p.ep=(val>>7)&15;
            p.token=p.pid; p.tokenSeq=p.seq;
        }
    } else if (p.data()) {
        if (n<3) {p.check=BadLength;return;}
        unsigned crc=0xffff;
        for(int k=1;k<n-2;k++) {
            crc^=byte(b[k]);
            for(int j=0;j<8;j++) crc=(crc>>1)^((crc&1)?0xa001:0);
        }
        if ((crc^0xffff)!=r16(b+n-2)) p.check=BadCrc16;
    } else if (n!=1) p.check=BadLength;
}
void Decoder::packet(Packet &p) {
    require(p.seq>=next && p.tick>=s.lastTick && p.seq<UINT64_MAX,"包序号或时间戳回退");
    if (p.seq>next && !unknownGap) ++s.gaps;
    bool adjacent=prev.seq && prev.seq+1==p.seq && prev.speed==p.speed;
    if(adjacent) p.delta=p.tick-prev.tick;
    const double us=double(p.delta)*1e6/s.hz;
    decode(p,adjacent && prev.pid==Ext && !prev.bad() && us<=2);
    if (adjacent && prev.token>=0 && !prev.bad() && !p.tokenPid()) {
        int rate=p.speed==2?480:12;
        int bound=(10*prev.raw.size()+rate-1)/rate+(rate==480?3:20);
        bool direct=prev.tokenPid();
        bool data=direct && p.data() && prev.pid!=Ping;
        bool hand=(direct && prev.pid==In && (p.pid==Nak || p.pid==Stall)) ||
                  (direct && prev.pid==Ping && (p.pid==Ack || p.pid==Nak || p.pid==Stall)) ||
                  (prev.data() && p.handshake() && (prev.token==Out || p.pid==Ack));
        if (us<=bound && (data || hand)) {
            p.token=prev.token;p.tokenSeq=prev.tokenSeq;p.addr=prev.addr;p.ep=prev.ep;
        }
    }
    prev=p; next=p.seq+1; unknownGap=false;
    s.lastTick=p.tick; s.packets++; s.counts[p.pid]++;
    s.errors+=p.bad(); s.setup+=p.isSetup();
}
void Decoder::notice(int k,u64 seq,u64 tick,const QByteArray &b) {
    prev=Packet(); s.notices++;
    if (k==3 && s.version==2) {
        require(b.size()==40 && seq>=next && tick>=s.lastTick,"非法汇总记录");
        const char *v=b.constData();
        u64 last=r64(v),end=r64(v+8),sof=r32(v+24),groups=r32(v+28),n=sof+3*groups;
        require(n && last>=seq && last<UINT64_MAX && last-seq==n-1 && end>=tick &&
                end-tick>=n-1 && tick/s.hz==end/s.hz && r64(v+16)==3*sof+7*groups &&
                r32(v+32)==1 && r32(v+36)==u32((sof?1:0)|(groups?2:0)),"汇总区间不一致");
        if(seq!=next && !unknownGap) ++s.gaps;
        next=last+1; s.filtered+=n;s.foldedSof+=sof; s.lpmGroups+=groups;
        s.lastTick=end;unknownGap=false;
    } else if(k==1 && b.startsWith("fifo lost ")) {
        bool ok=false;
        u64 n=b.mid(10,b.size()-18).toULongLong(&ok);
        require(b.endsWith(" packets") && ok && n && n<=UINT32_MAX && seq>=next &&
                (seq==next || unknownGap) && seq<=UINT64_MAX-n,"非法丢包记录");
        s.lost+=n; ++s.gaps; next=seq+n;unknownGap=false;
    } else if (k==1 || k==3 || k==4 || k==6) {
        ++s.gaps;unknownGap=true;
    }
}
void Decoder::block(const QByteArray &buf,QVector<Packet> &out) {
    require(!s.last && buf.size()>=64 && buf.size()<=65536,"块长度或结束标志错误");
    const char *b=buf.constData();
    int ver=r16(b+4);
    require(((ver==1 && buf.startsWith("UBA1")) || (ver==2 && buf.startsWith("UBA2"))) &&
            r16(b+6)==64 && r32(b+32)==u32(buf.size()-64) && r32(b+56)<=1 &&
            r64(b+24)>0 && r64(b+24)<=1000000000,"不支持的 UBA 块头");
    require(crc32(buf)==r32(b+60),QString("块 %1 的 CRC32 校验失败").arg(s.blocks));
    if(!s.blocks) { s.version=ver; s.hz=r64(b+24); s.run=r64(b+8); }
    require(ver==s.version && s.run==r64(b+8) && s.hz==r64(b+24) && s.blocks==r64(b+16),
            "运行号、时钟或块序号不一致");
    u64 first=0,last=0;u32 count=0;
    for(int off=64;off<buf.size();) {
        require(buf.size()-off>=24,"截断的记录头");
        auto h=b+off;
        int kind=byte(h[16]),speed=byte(h[17]),flags=r16(h+18),n=r16(h+20),padded=(n+7)&~7;
        off+=24;
        require(off+padded<=buf.size() && !r16(h+22) && kind<=6,"非法记录");
        for(int j=n;j<padded;j++) require(b[off+j]==0,"填充字节错误");
        u64 tick=r64(h),seq=r64(h+8);
        if(!count++) first=seq;
        last=seq;
        QByteArray data=buf.mid(off,n);
        if (!kind) {
            require(speed<=2 && flags<=1 && n,"无效 USB 记录");
            Packet p; p.seq=seq;p.tick=tick;p.raw=data;p.speed=speed;p.rx=flags;
            packet(p);out.append(std::move(p));
        } else {
            require(!speed && !flags,"无效事件标志");
            notice(kind,seq,tick,data);
        }
        off+=padded;
    }
    s.last=r32(b+56);
    require(count==r32(b+36) && first==r64(b+40) && last==r64(b+48) && (count||s.last),"记录索引错误");
    s.blocks++;s.bytes+=buf.size();
}

void exportPcap(const QString &path,const QVector<Packet> &packets,const QVector<int> &visible,u64 hz) {
    QSaveFile f(path);
    require(f.open(QIODevice::WriteOnly),f.errorString());
    QDataStream d(&f); d.setByteOrder(QDataStream::LittleEndian);
    d<<u32(0x0a0d0d0a)<<u32(28)<<u32(0x1a2b3c4d)<<quint16(1)<<quint16(0)<<u64(-1)<<u32(28);
    d<<u32(1)<<u32(32)<<quint16(288)<<quint16(0)<<u32(65535)<<quint16(9)<<quint16(1)<<u32(9)<<u32(0)<<u32(32);
    for(int i:visible) {
        auto &p=packets[i];
        u64 ns=p.tick/hz*1000000000ULL+((p.tick%hz)*1000000000ULL+hz/2)/hz;
        u32 n=p.raw.size(),pad=(-n)&3,len=32+n+pad;
        d<<u32(6)<<len<<u32(0)<<u32(ns>>32)<<u32(ns)<<n<<n;
        d.writeRawData(p.raw.constData(),int(n));
        d.writeRawData("\0\0\0",int(pad)); d<<len;
    }
    require(d.status()==QDataStream::Ok && f.commit(),"无法保存 PCAPNG");
}
}
