/* HP0 page to archive conversion. No MMIO, Linux or USB transport. */
#include "uba_pages.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Requires a little endian decoder
#endif

int uba_pages_init(struct uba_pages *s, uint64_t run, bool idle, uba_block_fn fn, void *context)
{
    if (!s || !fn || !run) return -EINVAL;
    memset(s,0,sizeof(*s));
    s->idle=idle;
    s->run=run; s->seq=1; s->used=UBA_HEADER;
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
    memcpy(b,s->idle ? "UBA2\2\0\100\0" : "UBA1\1\0\100\0",8);
    put(b+8,s->run,8); put(b+16,s->block++,8); put(b+24,60000000,8);
    put(b+32,s->used-64,4); put(b+36,s->records,4);
    put(b+40,s->records?s->first:0,8); put(b+48,s->records?s->last:0,8);
    put(b+56,last,4);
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
static int record(struct uba_pages *s, unsigned flags, unsigned gap, uint64_t fold)
{
    if (gap) {
        s->len=snprintf((char *)s->data,sizeof(s->data),"fifo lost %u packets",gap);
        s->gaps+=gap;
    }
    unsigned size=24+((s->len+7)&~7u);
    if (s->used+size>UBA_MAX_BLOCK) {
        int rc=seal(s,0);
        if (rc) return rc;
    }
    uint8_t *p=s->buf+s->used;
    if (!s->records) s->first=s->seq;
    s->last=s->seq;
    put(p,s->tick,8); put(p+8,s->seq,8);
    put(p+16,fold?3:gap?1:0,1); put(p+17,(gap||fold)?0:2,1);
    put(p+18,flags,2); put(p+20,s->len,2); put(p+22,0,2);
    memcpy(p+24,s->data,s->len);
    memset(p+24+s->len,0,size-24-s->len);
    s->seq+=fold?fold:gap?gap:1; s->records++; s->used+=size; s->len=0;
    return 0;
}
/* Return 1 on the terminal word. Flush and terminal markers start zero padding. */
int uba_pages_feed(struct uba_pages *s, const uint64_t page[UBA_PAGE_BYTES/8])
{
    if (!s || !page || s->closed || s->terminal) return -EPROTO;
    for (int i=0;i<UBA_PAGE_BYTES/8;i++) {
        uint64_t w=page[i];
        unsigned type=w>>56;
        if (s->span_phase || (type>=0xd0 && type<=0xd2)) {
            // A span may straddle a page. No interleaved packet or padding.
            if (!s->idle || s->len || type!=0xd0+s->span_phase) return -EPROTO;
            if (type!=0xd2 && ((w>>48)&255)) return -EBADMSG;
            if (type==0xd0) {
                if ((w&0xffffffffffffULL)<s->tick) return -EBADMSG;
                s->tick=w&0xffffffffffffULL;
                s->span_phase=1;
            } else if (type==0xd1) {
                s->span_end=w&0xffffffffffffULL;
                if (s->span_end<s->tick || s->span_end/60000000!=s->tick/60000000) return -EBADMSG;
                s->span_phase=2;
            } else {
                uint64_t sof=(w>>28)&0xfffffff, lpm=w&0xfffffff;
                uint64_t n=sof+3*lpm;
                if (!n || s->span_end-s->tick<n-1) return -EBADMSG;
                put(s->data,s->seq+n-1,8); put(s->data+8,s->span_end,8);
                put(s->data+16,3*sof+7*lpm,8);
                put(s->data+24,sof,4); put(s->data+28,lpm,4);
                put(s->data+32,1,4); put(s->data+36,(sof?1u:0u) | (lpm?2u:0u),4);
                s->len=40;
                int rc=record(s,0,0,n);
                if (rc) return rc;
                s->tick=s->span_end; s->filtered+=n; s->span_phase=0;
            }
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
                int rc=record(s,(type>>3)&1,0,0);
                if (rc) return rc;
            }
        } else if (type==0xe0 && (uint32_t)w) {
            if ((s->idle && s->len) || ((w>>32)&0xffffff)) return -EBADMSG;
            int rc=record(s,0,(uint32_t)w,0);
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
    if (!s || s->closed || !s->terminal || s->len || s->span_phase) return -EPROTO;
    s->closed=1;
    if (s->gaps!=lost || s->seq-1!=seen || s->filtered!=filtered) return -EBADMSG;
    return seal(s,1);
}
