/* No MMIO or FunctionFS. Test the same page API with a memory-only sink. */
#include "uba_pages.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

struct output { unsigned calls, finals; int error; };
static int emit(void *ctx,const uint8_t *block,size_t bytes)
{
    struct output *o=ctx;
    assert(bytes>=64 && !memcmp(block,"UBA",3));
    o->calls++;
    if (block[56]&1) o->finals++;
    return o->error;
}
int main(void)
{
    struct uba_pages s;
    struct output out={0};
    uint64_t page[UBA_PAGE_BYTES/8]={0x8000000000000ad2ULL,0x4000000000000000ULL,
                                    0xff00000000000000ULL};
    assert(!uba_pages_init(&s,1,UBA_FORMAT_RAW,emit,&out));
    assert(uba_pages_finish(&s,0,0,0)<0);
    assert(uba_pages_feed(&s,page)==1);
    assert(uba_pages_feed(&s,page)<0);
    assert(uba_pages_finish(&s,2,0,0)==-EBADMSG);
    assert(out.calls==0);
    assert(!uba_pages_init(&s,2,UBA_FORMAT_RAW,emit,&out));
    assert(uba_pages_feed(&s,page)==1);
    assert(!uba_pages_finish(&s,1,0,0));
    assert(uba_pages_finish(&s,1,0,0)<0 && out.finals==1);
    assert(!uba_pages_init(&s,3,UBA_FORMAT_FILTER,emit,&out));
    page[0]=0xd000000000000000ULL;
    page[1]=0xd100000000000000ULL+60000000;
    page[2]=0xd200000010000000ULL;
    page[3]=0xff00000000000000ULL;
    assert(uba_pages_feed(&s,page)==-EBADMSG);
    assert(!uba_pages_init(&s,4,UBA_FORMAT_FILTER,emit,&out));
    page[1]=0xd100000000000000ULL;
    assert(uba_pages_feed(&s,page)==1);
    assert(uba_pages_finish(&s,1,0,0)==-EBADMSG && out.finals==1);
    assert(!uba_pages_init(&s,5,UBA_FORMAT_FILTER,emit,&out));
    assert(uba_pages_feed(&s,page)==1);
    out.error=-EIO;
    assert(uba_pages_finish(&s,1,1,0)==-EIO);
    assert(!uba_pages_init(&s,6,UBA_FORMAT_RAW,emit,&out));
    page[0]=0xe000000100000001ULL;
    assert(uba_pages_feed(&s,page)==-EBADMSG);
    memset(page,0,sizeof(page));
    page[0]=0xd300000000000010ULL;
    page[1]=0xd40001225a100069ULL;
    page[2]=0xff00000000000000ULL;
    out.error=0;
    assert(!uba_pages_init(&s,7,UBA_FORMAT_RAW,emit,&out));
    assert(uba_pages_feed(&s,page)==-EPROTO); /* RAW must reject compact pairs */
    assert(!uba_pages_init(&s,8,UBA_FORMAT_FILTER,emit,&out));
    assert(uba_pages_feed(&s,page)==1 && s.seq==3 && s.tick==50);
    assert(!uba_pages_finish(&s,2,0,0));
    assert(!uba_pages_init(&s,9,UBA_FORMAT_FILTER,emit,&out));
    page[1]=0xd4004322c3100069ULL; /* no EP0 slicing */
    assert(uba_pages_feed(&s,page)==-EBADMSG);
    assert(!uba_pages_init(&s,10,UBA_FORMAT_FILTER,emit,&out));
    page[1]=0xd4004322c3108769ULL;
    assert(uba_pages_feed(&s,page)==-EPROTO); /* premature terminal */
    memset(page,0,sizeof(page));
    page[0]=0xd902000000000010ULL;
    page[1]=0x8000000000001069ULL;
    page[2]=0x4200000000001087ULL;
    page[3]=0xff00000000000000ULL;
    assert(!uba_pages_init(&s,11,UBA_FORMAT_RAW,emit,&out));
    assert(uba_pages_feed(&s,page)==-EPROTO);
    assert(!uba_pages_init(&s,12,UBA_FORMAT_FILTER,emit,&out));
    assert(uba_pages_feed(&s,page)==1 && s.trigger_id==2 && s.seq==2);
    assert(!uba_pages_finish(&s,1,0,0));
    page[1]=0xff00000000000000ULL;
    assert(!uba_pages_init(&s,13,UBA_FORMAT_FILTER,emit,&out));
    assert(uba_pages_feed(&s,page)==-EPROTO);
    /* A deferred EDIT reply cannot split TRIG# and its token. */
    for(unsigned i=0;i<510;i+=2) {
        page[i]=0x8000000000000ad2ULL;page[i+1]=0x4000000000000000ULL;
    }
    page[510]=0xd902000000000010ULL;
    page[511]=0x8000000000001069ULL;
    assert(!uba_pages_init(&s,14,UBA_FORMAT_FILTER,emit,&out));
    assert(!uba_pages_feed(&s,page) && s.awaiting_token && s.len==1);
    assert(!uba_pages_flush(&s) && s.awaiting_token);
    memset(page,0,sizeof(page));
    page[0]=0x420000000000d887ULL;page[1]=0xff00000000000000ULL;
    assert(uba_pages_feed(&s,page)==1 && !s.awaiting_token);
    assert(!uba_pages_finish(&s,256,0,0));
    /* A summary may straddle DMA pages, including a flush before DA. */
    for(unsigned i=0;i<508;i+=2) {
        page[i]=0x8000000000000ad2ULL;page[i+1]=0x4000000000000000ULL;
    }
    page[508]=0xd001000000000010ULL;
    page[509]=0xd100000000000060ULL;
    page[510]=0xd200000000000000ULL;
    page[511]=0xda00008700000002ULL;
    assert(!uba_pages_init(&s,15,UBA_FORMAT_FILTER,emit,&out));
    assert(!uba_pages_feed(&s,page) && s.span_phase==4);
    assert(!uba_pages_flush(&s));
    memset(page,0,sizeof(page));
    page[0]=0xdb00000000000010ULL;page[1]=0xdc00000000000050ULL;
    page[2]=0xdd00000400000040ULL;page[3]=0xff00000000000000ULL;
    assert(uba_pages_feed(&s,page)==1 && s.filtered==4 && s.seq==259);
    assert(!uba_pages_finish(&s,258,4,0));
    puts("PS page API PASS");
    return 0;
}
