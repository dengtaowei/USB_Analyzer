/* Per-capture endpoint accounting. No DMA access, window storage or encoding. */
#include "uba_stats.h"
#include "uba_contract.h"
#include <stdlib.h>
#include <string.h>

struct pipe_state {
    struct uba_counters sample;
    uint64_t last;
    unsigned used,epoch;
};
struct uba_stats {
    struct pipe_state pipes[4097];
    uint16_t keys[4097];
    unsigned nkeys,key,epoch;
    uint64_t token_tick;
    unsigned fs,stuff_slack,monitor,period_uf,have_data,split,ext;
    unsigned waiting,acked,one;
    uint64_t retries,toggles,missed,last_packet;
};


struct uba_stats *uba_stats_new(uint32_t opts,unsigned fs)
{
    struct uba_stats *w=calloc(1,sizeof(*w));
    if(w) {
        w->key=4096;w->fs=fs;
        w->monitor=(opts>>31)?((opts>>9)&4095):4097;
        w->period_uf=(opts>>21)&1023;
    }
    return w;
}

static unsigned bin(uint64_t x,const unsigned *edges)
{
    unsigned i=0;
    while(i<5 && x>edges[i]) i++;
    return i;
}
static void invalidate(struct uba_stats *w)
{
    w->key=4096;w->epoch++;w->have_data=w->split=w->ext=w->waiting=w->acked=0;
}
/* An explicit non-control pipe is required. Never infer the transfer type.
 * Mode zero checks binary toggle. Periodic mode only estimates service gaps. */
static void monitor_data(struct uba_stats *w,const struct pipe_state *c,unsigned pid,uint64_t tick)
{
    if(w->period_uf) {
        if(c->last && c->epoch==w->epoch) {
            uint64_t stride=(uint64_t)UBA_HS_SOF*w->period_uf;
            uint64_t slots=(tick-c->last+stride/2)/stride;
            if(slots>1) w->missed+=slots-1;
        }
    } else if(pid==0xc3 || pid==0x4b) {
        unsigned one=pid==0x4b;
        if(w->one==one) {
            w->retries+=w->waiting;
            w->toggles+=w->acked;
        }
        w->one=one;w->waiting=1;w->acked=0;
    } else w->waiting=w->acked=0;
}
static int token_ok(const uint8_t *p)
{
    unsigned t=p[1]|(unsigned)p[2]<<8,crc=31;
    for(unsigned i=0;i<11;i++) crc=(crc>>1)^(((crc^t>>i)&1)?20u:0u);
    return (crc^31)==(t>>11);
}
static void packet(struct uba_stats *w,unsigned pid,const uint8_t *p,unsigned n,
                   uint64_t tick,unsigned error)
{
    static const unsigned sizes[5]={0,8,64,192,512}, times[5]={7499,7500,7501,15000,60000};
    int token=pid==0x69 || pid==0xe1 || pid==0x2d || pid==0xb4;
    int data=pid==0xc3 || pid==0x4b || pid==0x87 || pid==0xf;
    if(error || tick-w->last_packet>=180000) invalidate(w);
    w->last_packet=tick;
    if(w->ext && pid==0xc3 && n==3) data=0;
    w->ext=pid==0xf0;
    unsigned lo=w->have_data?(w->fs?UBA_FS_ACK_MIN:4):(w->fs?UBA_FS_TOK_MIN:UBA_HS_TOK_MIN);
    unsigned hi=w->fs?(w->have_data?UBA_FS_ACK_MAX+w->stuff_slack:UBA_FS_TOK_MAX):UBA_HS_TOK_MAX;
    if(token && p && n==3 && !error && !w->split && token_ok(p)) {
        w->have_data=0;
        if(pid==0x2d) w->acked=w->waiting=0;
        unsigned ep=p[1]|((p[2]&7)<<8);
        w->key=ep+(pid==0x69?2048:0); w->token_tick=tick;
    } else if(tick<w->token_tick || tick-w->token_tick>hi || tick-w->token_tick<lo ||
              (!data && pid!=0xd2 && pid!=0x5a && pid!=0x1e && pid!=0x96)) w->key=4096;
    w->split=pid==0x78;
    struct pipe_state *c=w->pipes+w->key;
    if(!c->used) {c->used=1;w->keys[w->nkeys++]=(uint16_t)w->key;}
    c->sample.packets++;c->sample.nak+=pid==0x5a;c->sample.stall+=pid==0x1e;
    c->sample.errors+=!!error;
    if(data && n>=3 && !error) {
        if(w->key==w->monitor) monitor_data(w,c,pid,tick);
        if(c->last && c->epoch==w->epoch) {
            uint64_t dt=tick-c->last;
            if(!c->sample.shortest || dt<c->sample.shortest) c->sample.shortest=dt;
            if(dt>c->sample.longest) c->sample.longest=dt;
            c->sample.intervals[bin(dt,times)]++;
        }
        c->sample.lengths[bin(n-3,sizes)]++;
        c->sample.data++;c->sample.bytes+=n-3;c->last=tick;c->epoch=w->epoch;
        // No EOP timestamp survives compact DATA. Bound FS stuffing
        // conservatively (one bit per six data bits) for ACK attribution.
        w->token_tick=tick+n*(w->fs?40u:1u);w->have_data=1;
        w->stuff_slack=((8*n+5)/6)*5;
    } else if(!token) {
        if(w->key==w->monitor) {
            if((pid==0xd2 || pid==0x96) && w->have_data && w->waiting) {
                w->acked=1;w->waiting=0;
            } else if(pid==0x1e) w->acked=w->waiting=0;
        }
        w->key=4096;w->have_data=0;
    }
}

void uba_stats_accept(struct uba_stats *w,enum record_kind k,const uint8_t *p,unsigned n,
                      uint64_t tick,unsigned flags)
{
    if(k==PACKET) packet(w,p[0],p,n,tick,flags);
    if(k==PAIR) {
        packet(w,p[0],p,3,tick,0);
        packet(w,p[3],NULL,p[5]+256*p[6],tick+p[4],0);
    }
    if(k==GAP) invalidate(w);
    if(k==SPAN) {
        uint32_t sof=0,lpm=0;
        uint64_t end=tick;
        if(n==40) {
            memcpy(&end,p+8,8);
            memcpy(&sof,p+24,4);
            memcpy(&lpm,p+28,4);
        }
        // A pure SOF run ends the current transaction but preserves pipe history.
        // A mixed span, a real gap or a suspend-sized silence breaks continuity.
        if(!sof || lpm || tick-w->last_packet>=180000 ||
           end-tick>=(uint64_t)(sof?sof-1:0)*(w->fs?UBA_FS_SOF:UBA_HS_SOF)+180000) invalidate(w);
        w->key=4096;
        w->have_data=w->split=w->ext=0;
        w->last_packet=end;
    }
}

int uba_stats_report(struct uba_stats *w,uint64_t at,uba_report_fn emit,void *context)
{
    for(unsigned i=0;i<w->nkeys;i++) {
        unsigned k=w->keys[i];
        struct pipe_state *pipe=w->pipes+k;
        struct uba_monitor m={w->period_uf,w->retries,w->toggles,w->missed};
        int rc=emit(context,at,k,&pipe->sample,k==w->monitor?&m:NULL);
        if(rc) return rc;
        if(k==w->monitor) w->retries=w->toggles=w->missed=0;
        memset(&pipe->sample,0,sizeof(pipe->sample));
        pipe->used=0;
    }
    w->nkeys=0;
    return 0;
}
