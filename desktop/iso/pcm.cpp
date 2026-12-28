#include "pcm.h"
#include <algorithm>

namespace uba::iso {
QDataStream &operator<<(QDataStream &s,const Chunk &c){
    s<<c.first<<c.last<<c.tick<<c.span<<c.sof<<c.frame<<c.count<<c.segment;
    for(const auto &p:c.parts)s<<p.token<<p.data<<p.tick<<p.bytes;
    return s<<c.pcm;
}
QDataStream &operator>>(QDataStream &s,Chunk &c){
    s>>c.first>>c.last>>c.tick>>c.span>>c.sof>>c.frame>>c.count>>c.segment;
    for(auto &p:c.parts)s>>p.token>>p.data>>p.tick>>p.bytes;
    return s>>c.pcm;
}
QDataStream &operator<<(QDataStream &s,const Gap &g){
    return s<<g.first<<g.last<<g.tick<<g.span<<g.frame<<g.sof<<g.reason;
}
QDataStream &operator>>(QDataStream &s,Gap &g){
    return s>>g.first>>g.last>>g.tick>>g.span>>g.frame>>g.sof>>g.reason;
}
QJsonObject Gap::json(u64 hz)const{
    QJsonObject j{{"seq",double(first)},{"end_seq",double(last)},{"sof_seq",double(sof)},
        {"tick",double(tick)},{"time_s",double(tick)/hz},{"frame",double(frame)},
        {"reason",reason},{"duration_known",span!=0}};
    if(span)j["duration_s"]=double(span)/hz;
    return j;
}
QJsonObject Hit::json()const{
    return {{"token",QString::number(token)},{"data",QString::number(data)},{"sof",QString::number(sof)},
            {"begin",double(begin)},{"end",double(end)},{"tick",double(tick)}};
}

QString formatError(const Format &f){
    if(f.kind!=Kind::Audio || !f.pcm || f.channels<1 || f.slot<1 || f.slot>4 || f.bits<1 || f.bits>8*f.slot)
        return "请指定 Type I PCM、声道数、有效位宽和每声道字节数（1 至 4）";
    return {};
}
double scale(const Format &f){return std::ldexp(1.,f.bits-1);}
qint64 sample(const char *p,const Format &f){
    // USB Type I PCM is signed, little endian, left justified in the subslot.
    quint64 word=0;
    for(int i=0;i<f.slot;i++)word|=quint64(quint8(p[i]))<<(8*i);
    word>>=8*f.slot-f.bits;
    const qint64 sign=qint64(1)<<(f.bits-1);
    return (qint64(word)^sign)-sign;
}
void Level::add(double x,double limit){
    if(!count)minimum=maximum=x;
    minimum=qMin(minimum,x);maximum=qMax(maximum,x);
    sum+=x;squares+=x*x;++count;
    if(x<=-limit || x>=limit-1)++clips;
}
void Level::merge(const Level &b){
    if(!b.count)return;
    if(!count){*this=b;return;}
    minimum=qMin(minimum,b.minimum);maximum=qMax(maximum,b.maximum);
    sum+=b.sum;squares+=b.squares;clips+=b.clips;count+=b.count;
}
QJsonObject Level::json(double limit)const{
    auto db=[=](double v){return v?QJsonValue(20*std::log10(qAbs(v)/limit)):QJsonValue(QJsonValue::Null);};
    return {{"peak",peak()},{"peak_dbfs",db(peak())},{"rms",rms()},{"rms_dbfs",db(rms())},
            {"dc",dc()},{"dc_dbfs",db(dc())},{"clipped",double(clips)},{"samples",double(count)}};
}
void Bin::merge(const Bin &b){
    if(levels.isEmpty()){*this=b;return;}
    mixed=mixed || b.mixed || segment!=b.segment;
    end=b.end;until=b.until;
    for(int i=0;i<levels.size();++i)levels[i].merge(b.levels.at(i));
}
QJsonArray levelsJson(const Bin &bin,const Format &f){
    QJsonArray out;
    for(const auto &l:bin.levels)out.append(l.json(scale(f)));
    return out;
}
void RateSpan::service(u64 token,u64 data,int samples){
    if(!cycles)first=token;
    last=data;++cycles;frames+=samples;
}
QJsonObject RateSpan::json(const Format &f,u64 hz)const{
    QJsonObject result{{"first_token",double(first)},{"last_data",double(last)},{"cycles",double(cycles)},
        {"frames",double(frames)},{"clock_intervals",double(intervals)},{"clock_ticks",double(ticks)},
        {"clock_frames",double(measured)}};
    if(cycles)result["bus_hz"]=double(frames)*f.quantum()/f.period()/cycles;
    if(ticks)result["measured_hz"]=double(measured)*hz/ticks;
    return result;
}

Bin PcmIndex::measure(const Format &f,const Chunk &c,int from,int to)const{
    Bin bin;
    bin.segment=c.segment;
    bin.begin=c.frame+from;bin.end=c.frame+to;
    bin.tick=c.tick+c.span*from/c.count;bin.until=c.tick+c.span*to/c.count;
    bin.levels.resize(f.channels);
    auto levels=bin.levels.data();
    const auto *p=c.pcm.constData()+from*f.slot*f.channels;
    const double limit=scale(f);
    for(int i=from;i<to;i++)for(int ch=0;ch<f.channels;ch++,p+=f.slot)
        levels[ch].add(sample(p,f),limit);
    return bin;
}
void PcmIndex::append(const Format &f,Chunk c){
    c.frame=frames;
    c.segment=gaps.size();
    if(chunks.size()%blockSize==0){
        starts.append(frames);
        ticks.append(c.tick);
    }
    chunks.append(c);
    if(!c.count)return;
    frames+=c.count;
    auto bin=measure(f,c,0,c.count);
    total.merge(bin);
    if(!accumulated)overview.append(bin);else overview.last().merge(bin);
    if(++accumulated==group)accumulated=0;
    // Limit the live preview even for many channels. Original samples spill
    // to the session's private block index, independently of display scale.
    if(!accumulated && overview.size()>=qMax(128,8192/f.channels)){
        int n=overview.size()/2;
        for(int i=0;i<n;++i){
            auto pair=overview.at(2*i);pair.merge(overview.at(2*i+1));overview[i]=pair;
        }
        if(overview.size()%2)overview[n]=overview.last();
        accumulated=overview.size()%2?group:0;
        overview.resize(n+overview.size()%2);group*=2;
    }
}
int PcmIndex::blockFor(u64 n)const{
    return qMax(0,int(std::upper_bound(starts.begin(),starts.end(),n)-starts.begin())-1);
}
u64 PcmIndex::frameAtTick(u64 tick,BlockCache &cache)const{
    auto it=std::upper_bound(ticks.cbegin(),ticks.cend(),tick);
    if(it==ticks.cbegin())return frames;
    const int block=int(it-ticks.cbegin())-1;
    if(block!=cache.index){cache.rows=chunks.block(block);cache.index=block;}
    const auto &page=cache.rows;
    auto row=std::upper_bound(page.cbegin(),page.cend(),tick,[](u64 t,const Chunk &c){return t<c.tick;});
    if(row==page.cbegin())return frames;
    --row;
    if(!row->count || tick-row->tick>=row->span)return frames;
    return row->frame+(tick-row->tick)*row->count/row->span;
}
Hit PcmIndex::locate(const Format &f,u64 n,bool byPacket)const{
    if(!byPacket && n>=frames)return {};
    int i=byPacket?chunks.firstBlock(n):blockFor(n);
    if(i>=chunks.blocks())return {};
    int stride=f.channels*f.slot;
    for(const auto &c:chunks.block(i)){
        if(byPacket?(n<c.first || n>c.last):(n<c.frame || n>=c.frame+c.count))continue;
        int off=0;
        for(const auto &p:c.parts){
            if(!p.data)continue;
            if(byPacket?(p.data==n || p.token==n):((n-c.frame)*stride<u64(off+p.bytes))){
                return {p.token,p.data,c.sof,c.frame+off/stride,c.frame+(off+p.bytes+stride-1)/stride,p.tick};
            }
            off+=p.bytes;
        }
    }
    return {};
}
}
