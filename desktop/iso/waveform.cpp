#include "waveform.h"

namespace uba::iso {
FrameRange FrameRange::parse(const QString &value,u64 frames){
    if(value=="all")return {0,frames};
    const auto fields=value.split(':');
    bool first=false,last=false;
    FrameRange range{fields.value(0).toULongLong(&first),fields.value(1).toULongLong(&last)};
    require(fields.size()==2 && first && last && !value.contains('-'),"选区使用起始帧:结束帧");
    require(range.begin<range.end && range.end<=frames,"音频选区超出有效采样帧范围");
    return range;
}
Slice WaveformQuery::range(const PcmIndex &pcm,const Format &f,FrameRange range,int columns,const std::atomic_bool *cancel){
    const auto begin=range.begin,end=range.end,frames=pcm.frames;
    const auto &overview=pcm.overview;
    const auto &chunks=pcm.chunks;
    const auto &gaps=pcm.gaps;
    require(begin<end && end<=frames && columns>0,"音频选区超出有效采样帧范围");
    Slice out;
    const u64 step=qMax<u64>(1,(end-begin+columns-1)/columns);
    // A break must remain visible if it spans more than one pixel. Use a
    // conservative lower bound on the visible duration from whole buckets.
    u64 firstTick=UINT64_MAX,lastTick=0;
    for(const auto &v:overview)if(v.begin>=begin && v.end<=end){
        firstTick=qMin(firstTick,v.tick);
        lastTick=qMax(lastTick,v.until);
    }
    const auto pixelTicks=lastTick>firstTick?(lastTick-firstTick)/columns:0;
    auto subpixel=[&](u64 from,u64 to){return to>=from && to-from<=pixelTicks;};
    auto add=[&](const Bin &v){
        out.total.merge(v);
        if(!out.bins.isEmpty()){
            auto &prev=out.bins.last();
            const bool adjacent=!prev.mixed && !v.mixed && prev.segment==v.segment;
            const bool sameColumn=(prev.begin-begin)/step==(v.begin-begin)/step;
            if(sameColumn && (adjacent || subpixel(prev.tick,v.until))){
                prev.merge(v);
                return;
            }
        }
        out.bins.append(v);
    };
    // Whole preview buckets have exact extrema and sums. Read only the
    // boundary buckets, or raw frames when zooming below preview resolution.
    int cached=-1;
    QVector<Chunk> rows;
    auto raw=[&](u64 a,u64 b){
        for(int i=pcm.blockFor(a);i<chunks.blocks() && pcm.starts.at(i)<b;++i){
            if(cancel && *cancel)return;
            if(cached!=i){rows=chunks.block(i);cached=i;}
            for(const auto &c:qAsConst(rows)){
                u64 start=qMax(a,c.frame),stop=qMin(b,c.frame+c.count);
                while(start<stop){
                    u64 next=qMin(stop,start+step-(start-begin)%step);
                    add(pcm.measure(f,c,int(start-c.frame),int(next-c.frame)));
                    start=next;
                }
            }
        }
    };
    if((end-begin<=u64(columns)*128 && (begin!=0 || end!=frames || frames<u64(columns)*4)) ||
       overview.isEmpty())raw(begin,end);
    else for(const auto &v:overview){
        if(cancel && *cancel)return {};
        if(v.end<=begin || v.begin>=end)continue;
        // Merge extrema across a break only inside a single pixel. The
        // mixed flag prevents drawing a connection or inferring silence.
        const bool fits=!v.mixed || subpixel(v.tick,v.until);
        if(fits && v.begin>=begin && v.end<=end && (v.end-v.begin<=step || (begin==0 && end==frames)))add(v);
        else if(!v.mixed && v.end-v.begin>step){out={};raw(begin,end);break;}
        else raw(qMax(begin,v.begin),qMin(end,v.end));
    }
    for(int i=0;i<gaps.blocks() && out.marks.size()<2048;++i){
        if(cancel && *cancel)return {};
        if(!gaps.inTime(i,begin?out.total.tick:0,end==frames?UINT64_MAX:out.total.until))continue;
        for(const auto &g:gaps.block(i))if(g.frame>=begin && g.frame<=end && out.marks.size()<2048)out.marks.append(g);
    }
    return out;
}
}
