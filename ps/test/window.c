/* Standalone PS record ring, rollover, loss, timeout and statistics checks.
   With an argument, write a complete synthetic UBA2 archive for PC tests. */
#include "uba_window.h"
#include "uba_policy.h"
#include <stdio.h>
#include <assert.h>
#include <errno.h>
#include <string.h>
static int send(void *p,const uint8_t *b,size_t n)
{
    if(p && fwrite(b,1,n,(FILE *)p)!=n) return -EIO;
    return 0;
}
static void run(FILE *f,unsigned mode)
{
    struct uba_pages s;
    struct uba_request req={.profile=UBA_FILTER,.extended=1,.ms=1000,.run=22};
    req.bank[18]=mode==1?UINT32_MAX:1;
    req.bank[19]=mode==1?100:0;
    req.bank[20]=mode==1?256:0;
    req.bank[21]=60;
    req.bank[22]=9|64;
    req.bank[23]=1;
    req.bank[24]=1024u<<11;
    assert(!uba_validate_request(&req));
    assert(!uba_pages_init(&s,22,UBA_FORMAT_FILTER,send,f));
    assert(!uba_window_open(&s,&req,mode==2?80:350));
    uint32_t status[16]={0};
    for(unsigned i=1;i<=60;i++){
        uint64_t page[512]={0x80000000000000d2ULL+(uint64_t)i*30000*256,
                            0x4000000000000000ULL,0xf000000000000000ULL};
        if(i==58) {
            status[0]=9;status[1]=i*30000;status[3]=i;
            assert(!uba_window_event(&s,status,1,0));
        }
        int rc=uba_pages_feed(&s,page);
        if(i==60 && mode==2) {
            assert(rc==-ENOSPC);
            uba_window_close(&s);return;
        }
        assert(!rc);
    }
    uint64_t end[512]={0xff00000000000000ULL};
    assert(uba_pages_feed(&s,end)==1);
    assert(!uba_window_event(&s,status,1,1));
    assert(s.output_seq==(mode==1?1:6));
    assert(!uba_pages_finish(&s,60,0,0));
    uba_window_close(&s);
}
static void pipe_test(unsigned period,unsigned mode)
{
    struct uba_pages s;
    struct uba_request req={.profile=UBA_FILTER,.extended=1,.ms=100,.run=1};
    req.bank[1]=req.bank[18]=UINT32_MAX;
    req.bank[19]=10;
    req.bank[20]=0x80000100u|(2183u<<9)|(period<<21);
    req.bank[21]=60;
    assert(uba_validate_request(&req)==0);
    assert(uba_pages_init(&s,1,UBA_FORMAT_FILTER,send,NULL)==0);
    assert(uba_window_open(&s,&req,1024)==0);
    const uint8_t in[]={0x69,0x87,0xd8};
    const unsigned starts[]={100,7600,22600};
    for(unsigned i=0;i<3;i++) {
        if(i && mode) {
            s.tick=starts[i]-50;
            memset(s.data,0,40);
            if(mode==1) {
                s.data[0]=0xa5;s.len=3;
                assert(!s.keep(&s,PACKET,0,1));
            } else if(mode==2 || mode==3) {
                memcpy(s.data+8,&s.tick,8);s.data[24]=1;s.data[28]=mode==3;
                s.len=40;assert(!s.keep(&s,SPAN,0,mode==3?4:1));
            } else {
                s.len=8;s.data[0]=1;assert(!s.keep(&s,GAP,0,1));
            }
        }
        s.tick=starts[i];
        s.len=3;memcpy(s.data,in,3);assert(!s.keep(&s,PACKET,0,1));
        s.tick+=20;s.len=515;s.data[0]=0xc3;assert(!s.keep(&s,PACKET,0,1));
        if(i==1) {
            s.tick+=527;s.len=1;s.data[0]=0xd2;assert(!s.keep(&s,PACKET,0,1));
        }
    }
    uint32_t status[16]={0};
    assert(!uba_window_event(&s,status,1,1));
    const char *stat=(char *)s.buf+UBA_HEADER+24;
    if(mode==4) stat+=64; /* Two 32-byte GAP records before the first STAT. */
    unsigned size=(unsigned char)stat[-4];
    assert(size>=8 && !memcmp(stat+size-8,mode>2?(period?" 1 0 0 0":" 0 0 0 0"):(period?" 1 0 0 1":" 0 1 1 0"),8));
    uba_window_close(&s);
}
static void policy_test(void)
{
    uint32_t regs[144]={0};
    struct uba_request req={.profile=UBA_FILTER,.extended=1,.ms=200,.run=4};
    req.bank[1]=req.bank[18]=UINT32_MAX;
    req.bank[21]=60;req.bank[22]=UBA_EV_ACK;req.bank[23]=1;req.bank[24]=1024u<<11;
    struct uba_pending p={0};
    struct uba_reply out;
    assert(uba_policy_begin(regs,&p,&req,NULL,0)==-ENOTSUP);
    regs[UBA_WATCH_ID]=0x45565432;
    regs[UBA_ACK]=UINT32_MAX;
    assert(!uba_policy_begin(regs,&p,&req,NULL,0) && p.request==1);
    regs[UBA_ACK]=0;
    assert(!uba_policy_poll(regs,&p,&out));
    regs[UBA_ACK]=regs[UBA_APPLIED]=1;
    assert(uba_policy_poll(regs,&p,&out) && !out.error && out.generation==1);
    struct uba_request edit=req;edit.bank[22]=UBA_EV_NAK;
    assert(!uba_policy_begin(regs,&p,&req,&edit,0) && p.request==2);
    assert(regs[UBA_PROGRAM+45]&(1u<<UBA_EDIT_BIT));
    /* The PL observed a trigger while an EDIT was in flight. */
    regs[UBA_RESULT+14]=1;
    assert(uba_policy_poll(regs,&p,&out) && out.error==EBUSY && out.generation==1);
    assert(!uba_policy_begin(regs,&p,&req,&edit,0) && !p.request);
    assert(uba_policy_poll(regs,&p,&out) && out.error==EBUSY);
    regs[UBA_RESULT+14]=0;
    edit.bank[22]|=64;
    assert(!uba_policy_begin(regs,&p,&req,&edit,0));
    assert(uba_policy_poll(regs,&p,&out) && out.error==EINVAL);
    edit.bank[22]&=~64u;
    edit.ms++;
    assert(!uba_policy_begin(regs,&p,&req,&edit,0));
    assert(uba_policy_poll(regs,&p,&out) && out.error==EINVAL);
    edit.ms--;
    assert(!uba_policy_begin(regs,&p,&req,&edit,0));
    regs[UBA_APPLIED]=3;regs[UBA_RESULT+14]=33u<<16;regs[UBA_RESULT+15]=2;
    assert(uba_policy_poll(regs,&p,&out) && !out.error && out.generation==3 && out.tick==131105);
}
int main(int argc,char **argv)
{
    FILE *out=argc>1?fopen(argv[1],"wb"):NULL;
    assert(argc==1 || out);
    run(out,0);
    if(out) fclose(out);
    out=argc>2?fopen(argv[2],"wb"):NULL;
    run(out,1);
    if(out) fclose(out);
    run(NULL,2);
    for(unsigned i=0;i<=4;i++) {pipe_test(0,i);pipe_test(1,i);}
    policy_test();
    struct uba_pages bus;
    assert(!uba_pages_init(&bus,1,UBA_FORMAT_RAW,send,NULL));
    // 48-bit first and last, crossing the 32-bit boundary.
    uint32_t head[]={0xffffffff,0x00950000,65536,0x1101};
    assert(!uba_bus_event(&bus,head));
    assert(!memcmp(bus.buf+UBA_HEADER+24,"BUS 1 4294967295 4294967445 17",30));
    assert(bus.output_seq==1 && bus.tick==0 && !bus.len);
    head[3]=0x300;
    assert(uba_bus_event(&bus,head)==-EBADMSG);
    puts("PS window PASS");
    return 0;
}
