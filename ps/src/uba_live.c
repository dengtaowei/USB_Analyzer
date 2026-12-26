/* Fixed, bounded DMA ring. A single reader owns the consumer register.
 * No host supplied physical address, register offset or file name. */
#define _GNU_SOURCE
#include "uba_live.h"
#include "uba_window.h"
#include "uba_policy.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Requires a little endian PS
#endif
enum { RING = 0x38000000, BYTES = 1<<26, PAGE = UBA_PAGE_BYTES, PAGES = BYTES / PAGE };
enum { CTRL=16, TAIL, HEAD, DONE, STAT, LOSS, MAGIC, SEEN_LO=24, SEEN_HI, FOLD_LO, FOLD_HI, FILTER_ID, OPTIONS, RULES=48 };
static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (uint64_t)ts.tv_sec*1000 + ts.tv_nsec/1000000;
}
static int reserved(void)
{
    const char path[]="/proc/device-tree/reserved-memory/uba@38000000/reg";
    uint8_t bytes[8];
    int fd=open(path,O_RDONLY);
    if (fd<0) return 0;
    int n=read(fd,bytes,sizeof(bytes));
    close(fd);
    return n==8 && !memcmp(bytes,"\x38\0\0\0\x04\0\0\0",8) &&
        !access("/proc/device-tree/reserved-memory/uba@38000000/no-map",F_OK);
}
static void fence(void) { __sync_synchronize(); }
static int install(volatile uint32_t *r,const struct uba_request *req)
{
    struct uba_pending p={0};
    struct uba_reply result;
    int rc=uba_policy_begin(r,&p,req,NULL,0);
    if(rc) return rc;
    uint64_t until=now_ms()+100;
    while(!uba_policy_poll(r,&p,&result)) {
        if(now_ms()>until) return -ETIMEDOUT;
        usleep(10);
    }
    return -(int)result.error;
}
static int snapshot(volatile uint32_t *r,struct uba_pages *s,int final)
{
    uint32_t buf[16];
    for(unsigned i=0;i<16;i++) buf[i]=r[UBA_RESULT+i];
    return uba_window_event(s,buf,r[UBA_APPLIED],final);
}
/* Called only on an idle DMA lane. Switch the passive receiver, never
 * reset the PHY or change VBUS. A capture starts only after readback. */
static int listener_ok(volatile uint32_t *r,unsigned fs)
{
    return r[1]==fs && (r[2]&~12u)==(fs?0x00498811u:0x00488801u) && r[3]==0x00040424;
}
/* Probe ownership is asserted only for temporary non-driving HS -> FS
 * observation. FAIL removes it. Always verify normal readback after STOP. */
static int listening(volatile uint32_t *r,unsigned fs)
{
    uint32_t status=r[2];
    return r[1]==fs && r[3]==0x00040424 &&
        ((status&~12u)==(fs?0x00498811u:0x00488801u) ||
         (!fs && (status&128u) && !(status>>24) &&
          ((status>>16)==0x48 || (status>>16)==0x49)));
}
enum { BUS_ID=14, BUS_QUEUE=0x240/4, BUS_HEAD=0x250/4 };
static int drain_bus(volatile uint32_t *r,struct uba_pages *s)
{
    for(unsigned n=0;n<256 && (r[BUS_QUEUE]&1);n++) {
        if(s) {
            uint32_t v[4];
            for(unsigned i=0;i<4;i++) v[i]=r[BUS_HEAD+i];
            int rc=uba_bus_event(s,v);
            if(rc) return rc;
        }
        fence(); r[BUS_QUEUE]=1; fence();
    }
    return 0;
}
static int select_listener(volatile uint32_t *r,unsigned fs)
{
    if (listener_ok(r,fs)) return 0;
    if (!listener_ok(r,!fs)) return -ENOLINK;
    r[1]=fs; fence();
    uint64_t deadline=now_ms()+100;
    do {
        usleep(100);
        if (listener_ok(r,fs)) return 0;
    } while (now_ms()<deadline);
    return -ENOLINK;
}
static int capture(volatile uint32_t *r,volatile uint32_t *mem,struct uba_pages *s,
                   const struct uba_request *req,uba_stop_fn stop_requested)
{
    const uint32_t duration=req->ms;
    const enum uba_profile profile=req->profile;
    if (r[0]!=0x55414e31 || r[7]!=0x30000003 || r[MAGIC]!=0x444d4131) return -ENODEV;
    if (r[STAT]&4) return -EIO;
    if ((r[STAT]&7)!=2 || (r[CTRL]&1) || r[HEAD]!=r[TAIL]) return -EBUSY;
    if (profile!=UBA_TEST && select_listener(r,req->fs)) return -ENOLINK;
    if(r[BUS_ID]!=0x42555331) return -ENOTSUP;
    drain_bus(r,NULL); // clear leftovers from a cancelled transport
    uint32_t tail=r[TAIL],done=r[DONE];
    const bool gated=profile==UBA_FILTER;
    const unsigned mode=gated ? 4u : profile==UBA_TEST ? 2u : 0u;
    if (r[FILTER_ID]!=0x46494c54) return -ENOTSUP;
    if (gated) {
        int err=install(r,req);
        if(err) return err;
        for (int i=0;i<16;i++) r[RULES+i]=req->bank[2+i];
        r[OPTIONS]=req->bank[0];
        fence();
        if (r[OPTIONS]!=req->bank[0]) return -EIO;
        for (int i=0;i<16;i++) if (r[RULES+i]!=req->bank[2+i]) return -EIO;
    }
    r[CTRL]=mode; fence();
    // Mode crosses into ULPI before RUN. Wait for the selected path to settle.
    uint64_t deadline=now_ms()+100;
    while ((r[STAT]&16)!=(gated?16u:0u)) {
        if (now_ms()>deadline) return -ETIMEDOUT;
        usleep(50);
    }
    uint64_t start=now_ms(), next=start+40, heartbeat=start+1000, poll=start;
    deadline=start+duration+10000;
    r[CTRL]=mode|1; fence();
    int rc=0,stop=0;
    struct uba_pending pending={0};
    struct uba_reply reply;
    uint64_t submitted=0;
    for (;;) {
        uint64_t now=now_ms();
        int requested=0;
        if (!stop && stop_requested && !pending.request && !pending.error && now>=poll) {
            struct uba_request edit;
            requested=stop_requested(s->context,s->run,&edit);
            if(requested==UBA_REQUEST_EDIT) {
                requested=0;
                if(req->extended) {
                    rc=uba_policy_begin(r,&pending,req,&edit,s->trigger_id || r[DONE]!=done);
                    submitted=now;
                }
            }
            if (requested<0) rc=requested;
            poll=now+2;
        }
        // Do not interleave a reply with a TRIG# marker and its token.
        if(!rc && !s->awaiting_token && (pending.request || pending.error)) {
            if(uba_policy_poll(r,&pending,&reply))
                rc=uba_window_update(s,reply.generation,reply.tick,reply.error);
            else if(now-submitted>1000) rc=-ETIMEDOUT;
        }
        if(!stop && (requested || now-start>=duration || r[DONE]!=done)) {
            r[CTRL]=mode; fence(); stop=1; deadline=now+10000;
        }
        if ((r[STAT]&6)!=2) {rc=-EIO;break;}
        if (!rc && profile!=UBA_TEST && !listening(r,req->fs)) rc=-ENOLINK;
        if(!rc && !s->awaiting_token) rc=drain_bus(r,s);
        if (now>deadline) {rc=-ETIMEDOUT;break;}
        if (now>=next && !rc) {rc=uba_pages_flush(s);next=now+40;}
        if (now>=heartbeat && !rc && !stop) {
            rc=s->publish(s->context,NULL,0);
            if (rc>0) rc=-EIO;
            heartbeat=now+1000;
        }
        if (rc && !stop) {r[CTRL]=mode; fence();stop=1;deadline=now+10000;}
        uint32_t ready=r[HEAD]-tail;
        if (ready>PAGES) {rc=-EOVERFLOW;break;}
        if (!ready) {
            if (stop && r[DONE]!=done) {
                fence();
                if (r[HEAD]==tail && (rc || (!pending.request && !pending.error))) break;
            }
            usleep(100);
            continue;
        }
        fence();
        if (!rc) {
            uint64_t buf[PAGE/8];
            unsigned offset=(tail&(PAGES-1))*(PAGE/4);
            for (int i=0;i<PAGE/8;i++) {
                uint32_t lo=mem[offset+2*i],hi=mem[offset+2*i+1];
                buf[i]=lo|((uint64_t)hi<<32);
            }
            if(req->extended && r[UBA_RESULT]) rc=snapshot(r,s,0);
            int ret=rc?rc:uba_pages_feed(s,buf);
            if (ret<0) rc=ret;
        }
        fence(); r[TAIL]=++tail; fence();
    }
    r[CTRL]=mode; fence();
    if (!rc && (r[STAT]&7)!=2) rc=-EIO;
    if(!rc && profile!=UBA_TEST) {
        deadline=now_ms()+100;
        while(!listener_ok(r,req->fs)) {
            if(!listening(r,req->fs) || now_ms()>deadline) return -ENOLINK;
            usleep(50);
        }
        usleep(10); // allow final clipped intervals to cross the async FIFO
        rc=drain_bus(r,s);
        if(!rc && r[BUS_QUEUE]) rc=-EOVERFLOW; // never mark an incomplete trace LAST
    }
    if (!rc) {
        uint64_t seen=((uint64_t)r[SEEN_HI]<<32)|r[SEEN_LO];
        uint64_t folded=((uint64_t)r[FOLD_HI]<<32)|r[FOLD_LO];
        if(req->extended) rc=snapshot(r,s,1);
        if(!rc) rc=uba_pages_finish(s,seen,folded,r[LOSS]);
    }
    fprintf(stderr,"DMA run=%llu pages=%u records=%llu lost=%llu rc=%d\n",
        (unsigned long long)s->run,tail,(unsigned long long)(s->seq-1),
        (unsigned long long)s->gaps,rc);
    return rc;
}
int uba_live_request(const struct uba_request *req,uba_block_fn publish,void *context,
                     uba_stop_fn stop_requested)
{
    if (!publish || uba_validate_request(req)) return -EINVAL;
    if (!reserved()) return -ENODEV;
    int fd=open("/dev/mem",O_RDWR|O_SYNC);
    if (fd<0) return -errno;
    void *regs=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0x43d40000);
    void *mem=mmap(NULL,BYTES,PROT_READ,MAP_SHARED,fd,RING);
    close(fd);
    int rc=-ENOMEM;
    if (regs!=MAP_FAILED && mem!=MAP_FAILED) {
        struct uba_pages s;
        rc=uba_pages_init(&s,req->run,uba_capture_format(req->profile),publish,context);
        s.speed=req->fs?1:2;
        if (!rc) rc=uba_window_open(&s,req,BYTES);
        if (!rc) rc=capture(regs,mem,&s,req,stop_requested);
        uba_window_close(&s);
    }
    if (regs!=MAP_FAILED) munmap(regs,4096);
    if (mem!=MAP_FAILED) munmap(mem,BYTES);
    return rc;
}
