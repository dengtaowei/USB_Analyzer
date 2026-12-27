#include "protocol.h"
#include "uba_contract.h"
#include "metadata.h"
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
    if(original) return "PL_OK";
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
    if(triggerRule) return QString("硬件触发 · 规则 %1 · %2").arg(triggerRule).arg(pidName(pid));
    if(original) return QString("%1 B   硬件截短 · 首尾各 14 B").arg(payloadSize());
    if (bad()) return "异常  ·  "+status();
    if (isSetup()) return request()+QString("   wValue 0x%1   %2 B").arg(hex(r16(raw.constData()+3),4)).arg(r16(raw.constData()+7));
    if (pid==Sof) return QString("帧号 %1").arg(frame);
    if (pid==Lpm) return "链路电源管理";
    if (pid==Ext) return "扩展令牌";
    if (data()) {
        if (raw.size()==3) return "零长度数据包  ZLP";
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
        if(p.original) return;
        if (n<3) {p.check=BadLength;return;}
        unsigned crc=0xffff;
        for(int k=1;k<n-2;k++) {
            crc^=byte(b[k]);
            for(int j=0;j<8;j++) crc=(crc>>1)^((crc&1)?0xa001:0);
        }
        if ((crc^0xffff)!=r16(b+n-2)) p.check=BadCrc16;
    } else if (n!=1) p.check=BadLength;
}
static bool tokenDelay(int speed,u64 delta){
    if(speed==1)return delta>=UBA_FS_TOK_MIN && delta<=UBA_FS_TOK_MAX;
    return speed==2 && delta>=UBA_HS_TOK_MIN && delta<=UBA_HS_TOK_MAX;
}
void Decoder::packet(Packet &p) {
    require(!s.linkSpeed || s.linkSpeed==unsigned(p.speed),"包速率与采集声明不一致");
    s.speedMask|=1u<<p.speed;
    require(p.seq>=next && p.tick>=s.lastTick && p.seq<UINT64_MAX,"包序号或时间戳回退");
    if (p.seq>next && !unknownGap) ++s.gaps;
    bool adjacent=prev.seq && prev.seq+1==p.seq && prev.speed==p.speed;
    if(adjacent) p.delta=p.tick-prev.tick;
    const double us=double(p.delta)*1e6/s.hz;
    decode(p,adjacent && prev.pid==Ext && !prev.bad() && us<=2);
    if(expectTrigger){
        require(p.seq==s.triggerSeq && p.tick==s.triggerTick && !p.bad() && (p.speed==2 || p.speed==1) &&
                (p.pid==In || p.pid==Out || p.pid==Setup),"触发标记与令牌不一致");
        p.triggerRule=s.triggerRule;
        expectTrigger=false;
    }
    if (adjacent && prev.token>=0 && !prev.bad() && !p.tokenPid()) {
        int rate=p.speed==2?480:12;
        int bound=(10*prev.wireSize()+rate-1)/rate+(rate==480?3:20);
        bool direct=prev.tokenPid();
        bool data=direct && p.data() && prev.pid!=Ping;
        bool hand=(direct && prev.pid==In && (p.pid==Nak || p.pid==Stall)) ||
                  (direct && prev.pid==Ping && (p.pid==Ack || p.pid==Nak || p.pid==Stall)) ||
                  (prev.data() && p.handshake() && (prev.token==Out || p.pid==Ack));
        if (us<=bound && (data || hand)) {
            // Without an EOP timestamp the FS DATA stuffing time is unknown.
            const u64 bytes=u64(prev.wireSize());
            const bool timed=direct ? tokenDelay(p.speed,p.delta) :
                (p.speed==2 && p.delta>=bytes+4 && p.delta<=bytes+UBA_HS_TOK_MAX);
            p.inferred=prev.inferred || s.hz!=60000000 || !timed;
            p.token=prev.token;p.tokenSeq=prev.tokenSeq;p.addr=prev.addr;p.ep=prev.ep;
        }
    }
    prev=p; next=p.seq+1; unknownGap=false;
    s.lastTick=p.tick; s.packets++; s.counts[p.pid]++;
    s.errors+=p.bad(); s.setup+=p.isSetup();
}
static QVector<PollSummary> pollRows(const QByteArray &body){
    QVector<PollSummary> rows;
    require(body.size()>=40 && body.size()<=40+UBA_POLL_SLOTS*UBA_POLL_BYTES &&
            (body.size()-40)%UBA_POLL_BYTES==0,"非法汇总长度");
    for(int i=40;i<body.size();i+=UBA_POLL_BYTES){
        const char *p=body.constData()+i;
        rows.append({r32(p),r32(p+4),r64(p+8),r64(p+16),r32(p+24),r32(p+28)});
    }
    return rows;
}
void Decoder::notice(Boundary &event,const QByteArray &b) {
    const int k=event.kind;
    const u64 seq=event.seq,tick=event.tick;
    s.notices++;
    if(k==5){
        if(readMetadata(s,seq,tick,next,b))return;
        if(b.startsWith("TRIG#")){
            require(s.version==2 && !s.triggerRule && seq==next && tick>=s.lastTick &&
                    b.size()==6 && b.at(5)>='1' && b.at(5)<='4',"非法硬件触发标记");
            s.triggerRule=b.at(5)-'0';s.triggerSeq=seq;s.triggerTick=tick;
            expectTrigger=true;
        }
        return;
    }
    prev=Packet();
    if (k==3 && s.version==2) {
        require(b.size()>=40 && seq>=next && tick>=s.lastTick,"非法汇总记录");
        const char *v=b.constData();
        u64 last=r64(v),end=r64(v+8),sof=r32(v+24),groups=r32(v+28),n=sof+3*groups;
        u64 pairs=0;
        unsigned used[UBA_POLL_SLOTS]={},count=0;
        event.polls=pollRows(b);
        event.spanEnd=end;
        for(const auto &p:qAsConst(event.polls)){
            for(unsigned i=0;i<count;++i)require(used[i]!=p.key,"重复轮询管道");
            used[count++]=p.key;
            const u64 span=p.last-p.first;
            require(p.key<4096 && (p.key&127) && (p.key&1920) && (s.linkSpeed!=1 || !(p.key&2048)) &&
                    p.pairs && tick<=p.first && p.first<=p.last && p.last<end &&
                    (p.pairs==1 ? !span && !p.shortest && !p.longest :
                     p.shortest && p.longest>=p.shortest && p.longest<=span &&
                     u64(p.shortest)*(p.pairs-1)<=span && u64(p.longest)*(p.pairs-1)>=span),
                    "轮询管道计数或时间不一致");
            (p.key&2048?s.pingNakAddresses:s.inNakAddresses).set(p.key&127);
            pairs+=p.pairs;
        }
        n+=2*pairs;
        require(n && last>=seq && last<UINT64_MAX && last-seq==n-1 && end>=tick &&
                end-tick>=n-1 && tick/s.hz==end/s.hz && r64(v+16)==3*sof+7*groups+4*pairs &&
                r32(v+32)==1 && r32(v+36)==u32((sof?1:0)|(groups?2:0)|(pairs?4:0)),"汇总区间不一致");
        if(seq!=next && !unknownGap) ++s.gaps;
        next=last+1; s.filtered+=n;s.foldedSof+=sof; s.lpmGroups+=groups;s.summarizedNak+=pairs;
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
void Decoder::block(const QByteArray &buf,QVector<Packet> &out,QVector<Boundary> *markers) {
    require(!s.last && buf.size()>=64 && buf.size()<=65536,"块长度或结束标志错误");
    const char *b=buf.constData();
    int ver=r16(b+4);
    const u32 flagsWord=r32(b+56),rate=flagsWord>>UBA_BLOCK_SPEED_SHIFT;
    require(((ver==1 && buf.startsWith("UBA1")) || (ver==2 && buf.startsWith("UBA2"))) &&
            r16(b+6)==64 && r32(b+32)==u32(buf.size()-64) && rate<=2 && !(flagsWord & ~(1u|(3u<<UBA_BLOCK_SPEED_SHIFT))) &&
            r64(b+24)>0 && r64(b+24)<=1000000000,"不支持的 UBA 块头");
    require(crc32(buf)==r32(b+60),QString("块 %1 的 CRC32 校验失败").arg(s.blocks));
    if(!s.blocks) { s.version=ver; s.hz=r64(b+24); s.run=r64(b+8); s.linkSpeed=rate; if(rate)s.speedMask=1u<<rate; }
    require(rate==s.linkSpeed && ver==s.version && s.run==r64(b+8) && s.hz==r64(b+24) && s.blocks==r64(b+16),
            "运行号、时钟或块序号不一致");
    u64 first=0,last=0;u32 count=0;
    for(int off=64;off<buf.size();) {
        require(buf.size()-off>=24,"截断的记录头");
        auto h=b+off;
        int kind=byte(h[16]),speed=byte(h[17]),flags=r16(h+18),n=r16(h+20),padded=(n+7)&~7;
        off+=24;
        require(off+padded<=buf.size() && !r16(h+22) && kind<=7,"非法记录");
        for(int j=n;j<padded;j++) require(b[off+j]==0,"填充字节错误");
        u64 tick=r64(h),seq=r64(h+8);
        if(!count++) first=seq;
        last=seq;
        QByteArray data=buf.mid(off,n);
        require(!expectTrigger || !kind,"触发标记之后缺少原始令牌");
        require(!s.hasOmit || (kind!=0 && kind!=3 && kind!=7),"省略计数不能混入数据包");
        if (kind==7) {
            require(ver==2 && s.hz==60000000 && !speed && !flags && (n==7 || n==35)
                    && seq<UINT64_MAX-1 && tick<(1ULL<<48),"非法硬件压缩记录");
            Packet t,r;
            t.seq=seq;t.tick=tick;t.speed=rate==1?1:2;t.raw=data.left(3);
            int dt=byte(data[4]),size=r16(data.constData()+5);
            require(tokenDelay(t.speed,dt) && tick+dt<(1ULL<<48),"压缩记录时间错误");
            if(markers && seq>next && !unknownGap)markers->append({out.size(),seq,tick,1});
            packet(t);
            r.seq=seq+1;r.tick=tick+dt;r.speed=t.speed;r.raw=data.mid(3,1);
            if(n==7){
                require(!t.bad() && (t.pid==In || (t.speed==2 && t.pid==Ping)) && size==1 &&
                        byte(data[3])==0x5a,"非法 NAK 压缩记录");
                (t.pid==Ping?s.pingNakAddresses:s.inNakAddresses).set(t.addr);
                s.packedNak++;
            }else{
                int id=byte(data[3]);
                require(!t.bad() && (t.pid==In || t.pid==Out) && t.addr>0 && t.ep>0 &&
                        size>=67 && size<=1027 && (id==0xc3 || id==0x4b || id==0x87 || id==0x0f),
                        "非法 DATA 截短记录");
                r.original=size;r.raw+=data.mid(7,14);r.suffix=data.right(14);
                s.sliced++;s.omitted+=r.omittedPayload();
            }
            packet(r);
            out.append(std::move(t));out.append(std::move(r));
        } else if (!kind) {
            require(speed<=2 && flags<=1 && n,"无效 USB 记录");
            Packet p; p.seq=seq;p.tick=tick;p.raw=data;p.speed=speed;p.rx=flags;
            if(markers && seq>next && !unknownGap)markers->append({out.size(),seq,tick,1});
            packet(p);
            out.append(std::move(p));
        } else {
            require(!speed && !flags,"无效事件标志");
            const auto gaps=s.gaps,buses=s.busTotal;
            Boundary event{out.size(),seq,tick,kind};
            notice(event,data);
            if(markers){
                // Preserve clock loss and truncation. Only a missing prefix
                // on a filtered span turns that span into a capture gap.
                if(kind==3 && s.version==2 && s.gaps!=gaps)event.kind=1;
                if(kind==5)event.body=std::move(data);
                if(s.busTotal!=buses)event.bus=s.intervals.last();
                markers->append(std::move(event));
            }
        }
        off+=padded;
    }
    s.last=flagsWord&1;
    require(!s.last || !s.pendingBus.kind,"总线事件缺少终点");
    require(!s.last || !expectTrigger,"触发标记之后缺少原始令牌");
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
        d<<u32(6)<<len<<u32(0)<<u32(ns>>32)<<u32(ns)<<n<<u32(p.wireSize());
        d.writeRawData(p.raw.constData(),int(n));
        d.writeRawData("\0\0\0",int(pad)); d<<len;
    }
    require(d.status()==QDataStream::Ok && f.commit(),"无法保存 PCAPNG");
}
}
