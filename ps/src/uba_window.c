/* A bounded record ring on the PS side of the HP0 producer. It never
 * aliases the PL-owned 64 MiB. DMA pages are released even while waiting
 * for a trigger. Eviction is at a complete UBA record, including pairs. */
#include "uba_window.h"
#include "uba_stats.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stdarg.h>
#include <inttypes.h>

struct item {
    uint64_t tick, seq, count;
    uint32_t bytes;
    uint16_t flags,kind;
};
struct uba_window {
    unsigned char *mem;
    unsigned cap,read,used,clipped;
    uint64_t pre,trigger,base;
    int fired,only;
    struct uba_stats *stats;
    uint64_t period,next,omitted;
};

static int metadata(struct uba_pages *s,uint64_t tick,const char *fmt,...)
{
    char text[768];
    va_list args;
    va_start(args,fmt);
    int n=vsnprintf(text,sizeof(text),fmt,args);
    va_end(args);
    if (n<=0 || (size_t)n>=sizeof(text)) return -EOVERFLOW;
    return uba_emit(s,MARK,0,0,tick,text,(unsigned)n);
}
static void transfer(struct uba_window *w,unsigned at,void *bytes,unsigned n,int write)
{
    at%=w->cap;
    unsigned first=n<w->cap-at?n:w->cap-at;
    unsigned char *p=bytes;
    if(write) {
        memcpy(w->mem+at,p,first); memcpy(w->mem,p+first,n-first);
    } else {
        memcpy(p,w->mem+at,first); memcpy(p+first,w->mem,n-first);
    }
}
static uint64_t u64(const void *p) {uint64_t n;memcpy(&n,p,8);return n;}
static unsigned width(const struct item *h) {return sizeof(*h)+h->bytes;}
static int trim(struct uba_window *w,uint64_t tick,unsigned extra)
{
    uint64_t ref=w->fired?w->trigger:tick;
    while(w->used) {
        struct item h;
        transfer(w,w->read,&h,sizeof(h),0);
        uint64_t end=h.tick;
        if(h.kind==PAIR || h.kind==SPAN) {
            unsigned char b[16];
            transfer(w,w->read+sizeof(h),b,h.kind==SPAN?16:7,0);
            end=h.kind==SPAN?u64(b+8):end+b[4];
        }
        if(end+w->pre>=ref) {
            if(w->used+extra<=w->cap) break;
            if(w->fired && end>=ref) return -ENOSPC;
            w->clipped=1;
        }
        w->base=h.seq+h.count-1;
        w->read=(w->read+width(&h))%w->cap;
        w->used-=width(&h);
    }
    return 0;
}
static int replay(struct uba_pages *s,struct uba_window *w)
{
    int rc=trim(w,s->tick,0);
    if(rc) return rc;
    struct item h={0};
    if(w->used) transfer(w,w->read,&h,sizeof(h),0);
    rc=metadata(s,h.tick,"WINDOW %"PRIu64" %"PRIu64" %u %"PRIu64,
                w->base,h.tick,w->clipped,w->fired?w->trigger:0);
    while(!rc && w->used) {
        transfer(w,w->read,&h,sizeof(h),0);
        transfer(w,w->read+sizeof(h),s->data,h.bytes,0);
        if(h.kind==SPAN) {
            uint64_t last=u64(s->data)-w->base;
            memcpy(s->data,&last,8);
        }
        rc=uba_emit(s,(enum record_kind)h.kind,h.flags,h.count,h.tick,s->data,h.bytes);
        w->read=(w->read+width(&h))%w->cap;
        w->used-=width(&h);
    }
    return rc;
}
static int encode_stat(void *ctx,uint64_t at,unsigned k,const struct uba_counters *c,
                       const struct uba_monitor *m)
{
    char tail[128]="";
    if(m) snprintf(tail,sizeof(tail)," %u %"PRIu64" %"PRIu64" %"PRIu64,
                   m->period_uf,m->retries,m->toggles,m->missed);
    return metadata(ctx,at,"STAT %u %"PRIu64" %"PRIu64" %"PRIu64" %"PRIu64" %"PRIu64
        " %"PRIu64" %"PRIu64" %"PRIu64" %u %u %u %u %u %u %u %u %u %u %u %u%s",
        k,c->packets,c->bytes,c->data,c->nak,c->stall,c->errors,c->shortest,c->longest,
        c->lengths[0],c->lengths[1],c->lengths[2],c->lengths[3],c->lengths[4],c->lengths[5],
        c->intervals[0],c->intervals[1],c->intervals[2],c->intervals[3],c->intervals[4],c->intervals[5],tail);
}
static int accept_record(struct uba_pages *s,enum record_kind k,unsigned flags,uint64_t count)
{
    struct uba_window *w=s->policy;
    if(w->period) {
        if(s->tick>=w->next) {
            int rc=uba_stats_report(w->stats,w->next,encode_stat,s);
            if(rc) return rc;
            w->next=(s->tick/w->period+1)*w->period;
        }
        uba_stats_accept(w->stats,k,s->data,s->len,s->tick,flags);
        if(w->only && k!=GAP && k!=MARK) {w->omitted+=count;return 0;}
    }
    if(!w->mem) return uba_emit(s,k,flags,count,s->tick,s->data,s->len);
    if(k==MARK && !w->fired) {w->fired=1;w->trigger=s->tick;}
    struct item h={s->tick,s->seq,count,s->len,(uint16_t)flags,(uint16_t)k};
    if(width(&h)>w->cap) return -ENOSPC;
    int rc=trim(w,s->tick,width(&h));
    if(rc) return rc;
    unsigned at=w->read+w->used;
    transfer(w,at,&h,sizeof(h),1);
    transfer(w,at+sizeof(h),s->data,h.bytes,1);
    w->used+=width(&h);
    return 0;
}

int uba_window_open(struct uba_pages *s,const struct uba_request *req,unsigned capacity)
{
    if(!req->extended) return 0;
    struct uba_window *w=calloc(1,sizeof(*w));
    if(!w) return -ENOMEM;
    s->policy=w;
    if(req->bank[18]!=UINT32_MAX) {
        w->pre=60000ULL*req->bank[18]; w->cap=capacity; w->mem=malloc(capacity);
        if(!w->mem) {uba_window_close(s);return -ENOMEM;}
    }
    if(req->bank[19]) {
        w->next=w->period=60000ULL*req->bank[19];
        w->only=!!(req->bank[20]&256);
        w->stats=uba_stats_new(req->bank[20],s->speed==1);
        if(!w->stats) {uba_window_close(s);return -ENOMEM;}
    }
    s->keep=accept_record;
    return 0;
}
/* Sideband times are independent of page delivery order. Never advance
 * the packet cursor, fire the retention window or index a fake packet. */
int uba_bus_event(struct uba_pages *s,const uint32_t words[4])
{
    uint64_t first=words[0]|((uint64_t)(words[1]&65535)<<32);
    uint64_t last=(words[1]>>16)|((uint64_t)words[2]<<16);
    unsigned kind=words[3]&255, flags=words[3]>>8;
    if(kind<1 || kind>4 || flags>31 || first>last || (flags&3)==3 ||
       (kind==4 && (flags&~2u)) || s->awaiting_token) return -EBADMSG;
    return metadata(s,last,"BUS %u %"PRIu64" %"PRIu64" %u",kind,first,last,flags);
}
int uba_window_update(struct uba_pages *s,unsigned generation,uint64_t tick,unsigned err)
{
    return metadata(s,s->tick,"RECFG %u %"PRIu64" %u",generation,tick,err);
}
static uint64_t join(const uint32_t *p) {return p[0]|(uint64_t)p[1]<<32;}
int uba_window_event(struct uba_pages *s,const uint32_t status[16],unsigned generation,int final)
{
    struct uba_window *w=s->policy;
    if(!w) return 0;
    if(status[0] && !w->fired) {w->fired=1;w->trigger=join(status+1);}
    if(!final) return 0;
    int rc=w->mem?replay(s,w):0;
    if(!rc && w->period) rc=uba_stats_report(w->stats,s->tick,encode_stat,s);
    if(!rc && w->only) rc=metadata(s,s->tick,"OMIT %"PRIu64" %"PRIu64,w->omitted,s->tick);
    for(int i=0;!rc && i<=5;i+=5) if(status[i]) {
        uint64_t seq=join(status+i+3);
        rc=metadata(s,s->tick,"%s %u %"PRIu64" %"PRIu64,i?"NOTE":"WATCH",
            status[i],join(status+i+1),!w->only && seq>w->base?seq-w->base:0);
    }
    if(!rc) rc=metadata(s,s->tick,"COUNTS %u %u %u %u %u %"PRIu64,
        generation,status[10],status[11],status[12],status[13],join(status+14)>>16);
    return rc;
}
void uba_window_close(struct uba_pages *s)
{
    struct uba_window *w=s->policy;
    if(w) {free(w->mem);free(w->stats);free(w);s->policy=NULL;s->keep=NULL;}
}
