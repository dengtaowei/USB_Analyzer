#include "iso.h"
#include "wav.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QtEndian>

namespace uba::iso {
namespace {
QByteArray header(const Format &f,u64 size){
    const int stride=f.slot*f.channels;
    const bool ext=f.bits!=8*f.slot || f.channels>2;
    require(size+(size&1)+60<=UINT32_MAX && u64(f.rate)*stride<=UINT32_MAX,"超过 WAV 容量，请缩小选区");
    QByteArray bytes;
    QDataStream out(&bytes,QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF",4);out<<u32(size+(size&1)+(ext?60:36));
    out.writeRawData("WAVEfmt ",8);
    out<<u32(ext?40:16)<<quint16(ext?0xfffe:1)<<quint16(f.channels)<<u32(f.rate)
       <<u32(u64(f.rate)*stride)<<quint16(stride)<<quint16(8*f.slot);
    if(ext){
        out<<quint16(22)<<quint16(f.bits)<<u32(0);
        out.writeRawData(QByteArray::fromHex("0100000000001000800000aa00389b71").constData(),16);
    }
    out.writeRawData("data",4);out<<u32(size);
    return bytes;
}
void write(QFile &file,const QByteArray &data){
    require(file.write(data)==data.size(),"写入失败，请检查磁盘空间");
}
}
QJsonObject exportWav(const Stream &s,u64 hz,QString path,FrameRange range,double gainDb,bool fill,const std::atomic_bool *cancel){
    const auto first=range.begin,end=range.end;
    const auto &a=s.audio.pcm;
    const auto &f=s.fmt;
    path=QDir::fromNativeSeparators(path);
    require(QDir::isAbsolutePath(path) && !path.startsWith("//") && !path.startsWith(':') &&
            !path.contains(QChar::Null) && path.endsWith(".wav",Qt::CaseInsensitive),"需要本地 .wav 文件绝对路径");
    require(formatError(f).isEmpty() && f.rate>0,"请先确认 Type I PCM 格式和标称采样率");
    require(first<end && end<=a.frames,"无可导出的完整 PCM 或选区无效");
    require(gainDb>=-60 && gainDb<=60,"增益须在 ±60 dB 内");
    const int stride=f.channels*f.slot;
    const auto gain=std::pow(10.,gainDb/20.);
    const qint64 limit=qint64(scale(f));
    QFile wav(path),side(path+".gaps.json");
    require(wav.open(QIODevice::WriteOnly|QIODevice::NewOnly),"无法新建 WAV，文件可能已存在 "+path);
    try{
        require(side.open(QIODevice::WriteOnly|QIODevice::NewOnly),"无法新建缺口清单，文件可能已存在");
        write(wav,header(f,(end-first)*stride));
        write(side,"[\n");
        u64 inserted=0,clipped=0,entries=0,written=0;
        int page=0,index=0;
        QVector<Gap> gaps;
        auto emitGaps=[&](u64 pos){
            while(true){
                if(index==gaps.size()){
                    if(page>=a.gaps.blocks())break;
                    gaps=a.gaps.block(page++);index=0;
                }
                const auto &g=gaps.at(index);
                if(g.frame>pos)break;
                ++index;
                if(g.frame<first || (g.frame==end && end<a.frames))continue;
                auto j=g.json(hz);
                u64 pad=0;
                if(fill && g.span && (g.reason=="NO_TOKEN" || g.reason=="NO_RESPONSE" ||
                   g.reason=="NO_OUT_DATA" || g.reason=="ZLP_RUN") &&
                   g.span<=UINT64_MAX/u64(f.rate) && (g.span*f.rate)%hz==0){
                    pad=g.span*f.rate/hz;
                    header(f,(end-first+inserted+pad)*stride);
                    for(u64 n=pad*stride;n;){
                        require(!cancel || !*cancel,"导出已取消");
                        int count=int(qMin<u64>(n,65536));
                        write(wav,QByteArray(count,f.slot==1?char(128):char(0)));n-=count;
                    }
                    inserted+=pad;
                }
                j["inserted_frames"]=double(pad);
                if(entries++)write(side,",\n");
                write(side,QJsonDocument(j).toJson(QJsonDocument::Compact));
            }
        };
        for(int i=a.blockFor(first);i<a.chunks.blocks() && a.starts.at(i)<end;++i){
            require(!cancel || !*cancel,"导出已取消");
            for(const auto &c:a.chunks.block(i)){
                const u64 b=qMax(first,c.frame),e=qMin(end,c.frame+c.count);
                if(b>=e)continue;
                emitGaps(b);
                auto bytes=c.pcm.mid(int(b-c.frame)*stride,int(e-b)*stride);
                if(gainDb || f.slot==1){
                    auto p=bytes.data();
                    for(int off=0;off<bytes.size();off+=f.slot){
                        auto x=qRound64(sample(p+off,f)*gain);
                        if(x< -limit || x>=limit)++clipped;
                        quint64 raw=quint64(qBound(-limit,x,limit-1))<<(8*f.slot-f.bits);
                        if(f.slot==1)raw^=128; // RIFF uses unsigned eight-bit PCM.
                        for(int k=0;k<f.slot;++k)p[off+k]=char(raw>>(8*k));
                    }
                }
                write(wav,bytes);written+=e-b;
            }
        }
        emitGaps(end);
        require(written==end-first,"音频索引不完整");
        const u64 bytes=(written+inserted)*stride;
        if(bytes&1)write(wav,QByteArray(1,0));
        require(wav.seek(0),"无法更新 WAV 头");
        write(wav,header(f,bytes));write(side,"\n]\n");
        require(wav.flush() && side.flush(),"保存 WAV 或缺口清单失败");
        return {{"path",path},{"gap_path",side.fileName()},{"frames",double(written+inserted)},
            {"inserted_frames",double(inserted)},{"clipped",double(clipped)},{"gain_db",gainDb},
            {"rate",f.rate},{"first",double(first)},{"end",double(end)},{"gaps",double(entries)}};
    }catch(...){
        if(side.isOpen())side.remove();
        wav.remove();throw;
    }
}
}
