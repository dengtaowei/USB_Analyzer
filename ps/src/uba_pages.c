/* HP0 page to archive conversion. No MMIO, Linux or USB transport. */
#include "uba_pages.h"
#include "uba_contract.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Requires a little endian decoder
#endif

int uba_pages_init(struct uba_pages *s, uint64_t run, enum uba_format format, uba_block_fn fn, void *context)
{
    if (!s || !fn || !run || (unsigned)format>UBA_FORMAT_FILTER) return -EINVAL;
    memset(s,0,sizeof(*s));
    s->format=format;
    s->run=run; s->seq=s->output_seq=1; s->used=UBA_HEADER;
    s->publish=fn; s->context=context;
    for (unsigned i=0;i<256;i++) {
        uint32_t v=i;
        for (int j=0;j<8;j++) v=(v>>1)^(0xedb88320u & -(v&1u));
        s->table[i]=v;
    }
    return 0;
}
static void put(uint8_t *p, uint64_t n, unsigned bytes) { memcpy(p,&n,bytes); }
static int seal(struct uba_pages *s, unsigned last)
{
    if (!last && !s->records) return 0;
    uint8_t *b=s->buf;
    memcpy(b,s->format!=UBA_FORMAT_RAW ? "UBA2\2\0\100\0" : "UBA1\1\0\100\0",8);
    put(b+8,s->run,8); put(b+16,s->block++,8); put(b+24,60000000,8);
    put(b+32,s->used-64,4); put(b+36,s->records,4);
    put(b+40,s->records?s->first:0,8); put(b+48,s->records?s->last:0,8);
    put(b+56,last | (s->speed<<UBA_BLOCK_SPEED_SHIFT),4);
    uint32_t crc=~0u;
    for (unsigned i=0;i<s->used;i++) {
        if (i==60) i=64;
        if (i==s->used) break;
        crc=(crc>>8)^s->table[(crc^b[i])&255];
    }
    put(b+60,~crc,4);
    int rc=s->publish(s->context,b,s->used);
    s->used=UBA_HEADER; s->records=0;
    return rc>0 ? -EIO : rc;
}
/* Serialization has no knowledge of the page parser's pending phases. */
int uba_emit(struct uba_pages *s,enum record_kind kind,unsigned flags,uint64_t count,
             uint64_t tick,const void *data,unsigned len)
{
    if (!len || len>sizeof(s->data)) return -EINVAL;
    unsigned size=24+((len+7)&~7u);
    if (s->used+size>UBA_MAX_BLOCK) {
        int rc=seal(s,0);
        if (rc) return rc;
    }
    uint8_t *p=s->buf+s->used;
    if (!s->records) s->first=s->output_seq;
    s->last=s->output_seq;
    put(p,tick,8); put(p+8,s->output_seq,8);
    put(p+16,kind,1);
    // A pair inherits the session speed, even when no normal packets survive.
    put(p+17,kind==PACKET?(s->speed?s->speed:2):0,1);
    put(p+18,flags,2); put(p+20,len,2); put(p+22,0,2);
    memcpy(p+24,data,len);
    memset(p+24+len,0,size-24-len);
    s->output_seq+=count;
    s->records++; s->used+=size;
    return 0;
}
static int record(struct uba_pages *s,enum record_kind kind,unsigned flags,uint64_t count)
{
    int rc=s->keep ? s->keep(s,kind,flags,count) :
        uba_emit(s,kind,flags,count,s->tick,s->data,s->len);
    s->seq+=count;
    s->len=0;
    return rc;
}
static uint64_t get(const uint8_t *p,unsigned size)
{
    uint64_t v=0;
    memcpy(&v,p,size);
    return v;
}
/* One sequence interval covers all interleaved polls, SOFs and LPM groups.
 * Emit only after every row has arrived, even across a DMA page boundary. */
static int complete_span(struct uba_pages *s)
{
    uint64_t sof=get(s->data+24,4),lpm=get(s->data+28,4),pairs=0;
    for (unsigned i=0;i<s->span_pipes;i++) {
        const uint8_t *p=s->data+40+i*UBA_POLL_BYTES;
        unsigned key=get(p,4);
        uint64_t count=get(p+4,4),first=get(p+8,8),last=get(p+16,8);
        uint64_t lo=get(p+24,4),hi=get(p+28,4);
        if (!count || key>=4096 || !(key&127) || !(key&1920) ||
            (s->speed==1 && (key&2048)) || first<s->tick || last<first ||
            last>=s->span_end || (count==1 ? first!=last || lo || hi :
            !lo || hi<lo || hi>last-first || (count-1)*lo>last-first ||
            (count-1)*hi<last-first)) return -EBADMSG;
        for(unsigned j=0;j<i;j++)
            if(get(s->data+40+j*UBA_POLL_BYTES,4)==key) return -EBADMSG;
        pairs+=count;
    }
    uint64_t n=sof+3*lpm+2*pairs;
    if(!n || s->span_end-s->tick<n-1) return -EBADMSG;
    put(s->data,s->seq+n-1,8); put(s->data+8,s->span_end,8);
    put(s->data+16,3*sof+7*lpm+4*pairs,8);
    put(s->data+32,1,4);
    put(s->data+36,(sof?1u:0u)|(lpm?2u:0u)|(pairs?4u:0u),4);
    s->len=40+s->span_pipes*UBA_POLL_BYTES;
    int rc=record(s,SPAN,0,n);
    s->tick=s->span_end; s->filtered+=n; s->span_phase=0;
    return rc;
}
/* Return 1 on the terminal word. Flush and terminal markers start zero padding. */
int uba_pages_feed(struct uba_pages *s, const uint64_t page[UBA_PAGE_BYTES/8])
{
    if (!s || !page || s->closed || s->terminal) return -EPROTO;
    for (int i=0;i<UBA_PAGE_BYTES/8;i++) {
        uint64_t w=page[i];
        unsigned type=w>>56;
        if (s->awaiting_token) {
            // A page may end just after the D9 marker or the token header.
            // Keep sideband updates out until both token bytes are consumed.
            if (s->len) {
                if (s->len!=1 || type!=0x42) return -EPROTO;
            } else if (type!=0x80 || ((w>>8)&0xffffffffffffULL)!=s->tick ||
                       ((w&255)!=0x69 && (w&255)!=0xe1 && (w&255)!=0x2d)) return -EPROTO;
        }
        if (s->span_phase || (type>=0xd0 && type<=0xd2)) {
            unsigned phase=s->span_phase;
            unsigned want=phase<3 ? 0xd0+phase : 0xda+(phase-3)%4;
            if(s->format!=UBA_FORMAT_FILTER || s->len || type!=want)return -EPROTO;
            uint64_t payload=w&0xffffffffffffULL;
            if(!phase){
                s->span_pipes=(w>>48)&255;
                if(s->span_pipes>UBA_POLL_SLOTS || payload<s->tick)return -EBADMSG;
                s->tick=payload;
            }else if(phase==1){
                if(((w>>48)&255) || payload<s->tick || payload/60000000!=s->tick/60000000)
                    return -EBADMSG;
                s->span_end=payload;
            }else if(phase==2){
                put(s->data+24,(w>>28)&0xfffffff,4);
                put(s->data+28,w&0xfffffff,4);
            }else{
                uint8_t *p=s->data+40+(phase-3)/4*UBA_POLL_BYTES;
                if (type==0xda){
                    if((w>>44)&4095)return -EBADMSG;
                    put(p,(w>>32)&4095,4);put(p+4,w,4);
                }else if(type==0xdd){
                    put(p+24,(w>>28)&0xfffffff,4);put(p+28,w&0xfffffff,4);
                }else{
                    if((w>>48)&255)return -EBADMSG;
                    put(p+(type==0xdb?8:16),payload,8);
                }
            }
            if(++s->span_phase==3+4*s->span_pipes){
                int rc=complete_span(s);
                if(rc)return rc;
            }
        } else if (s->pair_phase || type==0xd3) {
            // One directory entry for two consecutive SOPs. A compact pair
            // can cross any page boundary, never a GAP, flush or terminal.
            if (s->format!=UBA_FORMAT_FILTER || type!=0xd3+s->pair_phase) return -EPROTO;
            if (type==0xd3) {
                if (s->len || ((w>>48)&255) || (w&0xffffffffffffULL)<s->tick)
                    return -EBADMSG;
                s->tick=w&0xffffffffffffULL;
                s->pair_phase=1;
                continue;
            }
            put(s->data+s->len,w,7);
            s->len+=7;
            if (type==0xd4) {
                unsigned tok=w&255, resp=(w>>24)&255, dt=(w>>32)&255, n=(w>>40)&65535;
                if (dt<(s->speed==1?UBA_FS_TOK_MIN:UBA_HS_TOK_MIN) ||
                    dt>(s->speed==1?UBA_FS_TOK_MAX:UBA_HS_TOK_MAX) || s->tick+dt>0xffffffffffffULL) return -EBADMSG;
                if (resp==0x5a) {
                    if (n!=1 || (tok!=0x69 && (s->speed==1 || tok!=0xb4))) return -EBADMSG;
                } else if ((tok!=0x69 && tok!=0xe1) || !(w&0x7f00) || !(w&0x78000) ||
                           n<67 || n>1027 ||
                           (resp!=0xc3 && resp!=0x4b && resp!=0x87 && resp!=0x0f))
                    return -EBADMSG;
            }
            if (s->data[3]==0x5a || type==0xd8) {
                int rc=record(s,PAIR,0,2);
                if (rc) return rc;
                s->tick+=s->data[4];
                s->pair_phase=0;
            } else ++s->pair_phase;
        } else if (type==0xd9) {
            unsigned id=(w>>48)&255;
            uint64_t tick=w&0xffffffffffffULL;
            if (s->format!=UBA_FORMAT_FILTER || s->trigger_id || s->len ||
                tick<s->tick || !id || id>4) return -EPROTO;
            s->trigger_id=id; s->awaiting_token=1; s->tick=tick;
            s->len=snprintf((char *)s->data,sizeof(s->data),"TRIG#%u",id);
            int rc=record(s,MARK,0,0);
            if (rc) return rc;
        } else if (type==0x80) {
            if (s->len) return -EPROTO;
            if (((w>>8)&0xffffffffffffULL)<s->tick) return -EBADMSG;
            s->tick=(w>>8)&0xffffffffffffULL;
            s->data[s->len++]=w;
        } else if (type==7 || ((type&0xf0)==0x40 && (type&7)!=7)) {
            unsigned n=type&7;
            if (!s->len || s->len+n>sizeof(s->data)) return -EBADMSG;
            memcpy(s->data+s->len,&w,n); s->len+=n;
            if (type!=7) {
                s->awaiting_token=0;
                int rc=record(s,PACKET,(type>>3)&1,1);
                if (rc) return rc;
            }
        } else if (type==0xe0 && (uint32_t)w) {
            if ((s->format!=UBA_FORMAT_RAW && s->len) || ((w>>32)&0xffffff)) return -EBADMSG;
            unsigned lost=(uint32_t)w;
            s->len=snprintf((char *)s->data,sizeof(s->data),"fifo lost %u packets",lost);
            s->gaps+=lost;
            int rc=record(s,GAP,0,lost);
            if (rc) return rc;
        } else if (type==0xf0 || type==0xff) {
            if (s->len || (w<<8)) return -EBADMSG;
            for (i++;i<UBA_PAGE_BYTES/8;i++) if (page[i]) return -EBADMSG;
            s->terminal=type==0xff;
            return s->terminal;
        } else return -EPROTO;
    }
    return 0;
}


int uba_pages_flush(struct uba_pages *s)
{
    if (!s || s->closed) return -EPROTO;
    return seal(s,0);
}

int uba_pages_finish(struct uba_pages *s,uint64_t seen,uint64_t filtered,uint32_t lost)
{
    if (!s || s->closed || !s->terminal || s->len || s->span_phase || s->pair_phase) return -EPROTO;
    s->closed=1;
    if (s->gaps!=lost || s->seq-1!=seen || s->filtered!=filtered) return -EBADMSG;
    return seal(s,1);
}
