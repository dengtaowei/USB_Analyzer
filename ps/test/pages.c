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
    if (block[56]) o->finals++;
    return o->error;
}
int main(void)
{
    struct uba_pages s;
    struct output out={0};
    uint64_t page[UBA_PAGE_BYTES/8]={0x8000000000000ad2ULL,0x4000000000000000ULL,
                                    0xff00000000000000ULL};
    assert(!uba_pages_init(&s,1,false,emit,&out));
    assert(uba_pages_finish(&s,0,0,0)<0);
    assert(uba_pages_feed(&s,page)==1);
    assert(uba_pages_feed(&s,page)<0);
    assert(uba_pages_finish(&s,2,0,0)==-EBADMSG);
    assert(out.calls==0);
    assert(!uba_pages_init(&s,2,false,emit,&out));
    assert(uba_pages_feed(&s,page)==1);
    assert(!uba_pages_finish(&s,1,0,0));
    assert(uba_pages_finish(&s,1,0,0)<0 && out.finals==1);
    assert(!uba_pages_init(&s,3,true,emit,&out));
    page[0]=0xd000000000000000ULL;
    page[1]=0xd100000000000000ULL+60000000;
    page[2]=0xd200000010000000ULL;
    page[3]=0xff00000000000000ULL;
    assert(uba_pages_feed(&s,page)==-EBADMSG);
    assert(!uba_pages_init(&s,4,true,emit,&out));
    page[1]=0xd100000000000000ULL;
    assert(uba_pages_feed(&s,page)==1);
    assert(uba_pages_finish(&s,1,0,0)==-EBADMSG && out.finals==1);
    assert(!uba_pages_init(&s,5,true,emit,&out));
    assert(uba_pages_feed(&s,page)==1);
    out.error=-EIO;
    assert(uba_pages_finish(&s,1,1,0)==-EIO);
    assert(!uba_pages_init(&s,6,false,emit,&out));
    page[0]=0xe000000100000001ULL;
    assert(uba_pages_feed(&s,page)==-EBADMSG);
    puts("PS page API PASS");
    return 0;
}
