#include "captureclient.h"
#include "metadata.h"
#include <QtEndian>
#include <QElapsedTimer>

namespace uba {
using Mode=CapturePolicy::Mode;
static QByteArray command(const char *tag,u32 ms=0,u64 run=0){
    QByteArray b(tag,4);b.resize(16);
    qToLittleEndian(ms,b.data()+4);qToLittleEndian(run,b.data()+8);
    return b;
}
static u64 reply(Stream &link,const char *expected){
    auto h=link.read(16);
    require(h.size()==16 && h.startsWith(expected),"PS 响应与请求不一致");
    auto err=qFromLittleEndian<u32>(h.constData()+4);
    require(err!=95,"当前板端不支持所选硬件模式，请确认位流和 PS 软件版本一致");
    require(!err,QString("板端采集错误 %1，请检查 PHY 和板端状态").arg(err));
    return qFromLittleEndian<u64>(h.constData()+8);
}
CaptureClient::CaptureClient(std::unique_ptr<Stream> stream,const CapturePolicy &p)
    :link(std::move(stream)),policy(p){
    require(bool(link),"缺少上传通道");
    link->send(command("CAP2"));
    auto caps=reply(*link,"CAP2");
    require(!policy.fullSpeed() || (caps&UBA_CAP_FS),"板端不支持 FS，请更新 PL 位流和 PS 镜像");
    require(!policy.summaryMs() || (caps&UBA_CAP_POLL_SUMMARY),"板端尚不支持轮询汇总，请更新 PL 和 PS 或选择无损轮询");
    require(caps&UBA_CAP_STOP,"当前 PS 固件不支持手动停止，请升级 SD 卡镜像");
    require(!policy.extended() || (caps&UBA_CAP_WATCH),"请更新支持事件程序的 PL 和 PS 固件");
    require(policy.mode()!=Mode::Filter || (caps&UBA_CAP_FILTER),"板端未支持 FILTER，请更新 PL 位流和 PS 上传服务");
}
const char *CaptureClient::blockTag() const{
    return policy.mode()==Mode::Raw ? "BLK1" : "BLK2";
}
void CaptureClient::start(u32 ms,u64 id){
    require(!run && id && ms>=100 && ms<=u32(policy.maxMs()),"采集时长或运行号无效");
    const char *tag=policy.mode()==Mode::Raw?"REC1":"FILT";
    const u32 options=policy.fullSpeed() ? (1u<<UBA_START_FS_BIT) : 0;
    link->send(command(tag,ms|options,id)+policy.registers());
    run=id;active=true;
}
void CaptureClient::stop(){
    if(!active || stopping)return;
    link->send(command("STOP",0,run));
    stopping=true;
}
QByteArray CaptureClient::receive(){
    require(active,"采集未启动");
    auto n=reply(*link,blockTag());
    if(!n)return {};
    require(n>=64 && n<=65536 && !(n&7),"无效的实时块长度");
    auto b=link->read(int(n));
    require(b.size()==int(n),"实时块不完整");
    return b;
}
void CaptureClient::validate(const Stats &stats,const QVector<Boundary> &markers){
    require(stats.run==run && stats.version==(policy.mode()==Mode::Raw?1:2) &&
            stats.hz==60000000,"实板归档版本或时钟不匹配");
    require(policy.fullSpeed() ? (stats.linkSpeed==1 && stats.speedMask==2u) : (!stats.speedMask || stats.speedMask==4u),"归档包速率与监听速率不一致");
    if(stats.last)active=false;
    validateMetadata(stats,policy);
    require(!stats.triggerRule || (stats.watchCause?policy.hasWatch():policy.allowsTrigger(stats.triggerRule)),"板端返回未请求的触发标记");
    require(policy.summaryMs() || !stats.summarizedNak,"板端意外汇总了 NAK");
    const auto &poll=policy.polls();
    require((stats.inNakAddresses & ~poll.addresses(false)).none() &&
            (stats.pingNakAddresses & ~poll.addresses(true)).none(),
            "板端压缩或汇总的 NAK 地址或令牌类型不符合采集策略");
    for(const auto &m:markers)
        if(!m.polls.isEmpty())
            require(m.tick/poll.epochTicks()==m.spanEnd/poll.epochTicks(),"轮询汇总跨越了请求的时间窗口");
    require(policy.packsNak() || !stats.packedNak,"板端意外压缩了 NAK");
    require(policy.slices() || !stats.sliced,"板端意外截短了数据");
    require((policy.foldsSof() || !stats.foldedSof) && (policy.foldsLpm() || !stats.lpmGroups),
            "板端意外汇总了数据");
}
CaptureClient::~CaptureClient(){
    if(!active)return;
    // Best effort: drain the transport on disk errors or rejected blocks.
    try{
        stop();
        QElapsedTimer wait;wait.start();
        while(wait.elapsed()<6000){
            const auto b=receive();
            if(!b.isEmpty() && (b.at(56)&1))break;
        }
    }catch(...){}
}
}
