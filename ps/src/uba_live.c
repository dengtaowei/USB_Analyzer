/* Fixed, bounded DMA ring. A single reader owns the consumer register.
 * No host supplied physical address, register offset or file name. */
#define _GNU_SOURCE
#include "uba_live.h"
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
enum { CTRL=16, TAIL, HEAD, DONE, STAT, LOSS, MAGIC, IDLE_ID, SEEN_LO, SEEN_HI, FOLD_LO, FOLD_HI };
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
static int capture(volatile uint32_t *r,volatile uint32_t *mem,struct uba_pages *s,
                   uint32_t duration,int profile,uba_stop_fn stop_requested)
{
    if (r[0]!=0x55414e31 || r[7]!=0x30000002 || r[MAGIC]!=0x444d4131) return -ENODEV;
    if (r[STAT]&4) return -EIO;
    if ((r[STAT]&7)!=2 || (r[CTRL]&1) || r[HEAD]!=r[TAIL]) return -EBUSY;
    if (profile!=UBA_TEST && (r[1]!=0 || (r[2]&~12u)!=0x00488801 || r[3]!=0x00040424))
        return -ENOLINK;
    uint32_t tail=r[TAIL],done=r[DONE];
    const unsigned mode=profile==UBA_TEST?2:s->idle?4:0;
    if (s->idle && r[IDLE_ID]!=0x49444c31) return -ENOTSUP;
    r[CTRL]=mode; fence();
    // Mode crosses into ULPI before RUN. Wait for the selected path to settle.
    uint64_t deadline=now_ms()+100;
    while ((r[STAT]&16)!=(s->idle?16u:0u)) {
        if (now_ms()>deadline) return -ETIMEDOUT;
        usleep(50);
    }
    uint64_t start=now_ms(), next=start+40, heartbeat=start+1000, poll=start;
    deadline=start+duration+10000;
    r[CTRL]=mode|1; fence();
    int rc=0,stop=0;
    for (;;) {
        uint64_t now=now_ms();
        int requested=0;
        if (!stop && stop_requested && now>=poll) {
            requested=stop_requested(s->context,s->run);
            if (requested<0) rc=requested;
            poll=now+2;
        }
        // Both stop paths drain the DMA ring and check the hardware counters.
        if (!stop && (requested || now-start>=duration)) {
            r[CTRL]=mode; fence(); stop=1; deadline=now+10000;
        }
        if ((r[STAT]&6)!=2) {rc=-EIO;break;}
        if (!rc && profile!=UBA_TEST && (r[2]&~12u)!=0x00488801) rc=-ENOLINK;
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
                if (r[HEAD]==tail) break;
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
            int ret=uba_pages_feed(s,buf);
            if (ret<0) rc=ret;
        }
        fence(); r[TAIL]=++tail; fence();
    }
    r[CTRL]=mode; fence();
    if (!rc && (r[STAT]&7)!=2) rc=-EIO;
    if (!rc) {
        // IDL1 exposes a final SOP count for RAW, TEST and IDLE alike.
        // Older RAW-only images have no hardware observation register.
        uint64_t seen=s->seq-1,folded=0;
        if (r[IDLE_ID]==0x49444c31) {
            seen=((uint64_t)r[SEEN_HI]<<32)|r[SEEN_LO];
            folded=((uint64_t)r[FOLD_HI]<<32)|r[FOLD_LO];
        }
        rc=uba_pages_finish(s,seen,folded,r[LOSS]);
    }
    fprintf(stderr,"DMA run=%llu pages=%u records=%llu lost=%llu rc=%d\n",
        (unsigned long long)s->run,tail,(unsigned long long)(s->seq-1),
        (unsigned long long)s->gaps,rc);
    return rc;
}
int uba_live(uint64_t run,uint32_t ms,int profile,uba_block_fn publish,void *context,uba_stop_fn stop_requested)
{
    if (!publish || profile<UBA_RAW || profile>UBA_IDLE || !run || ms<100 ||
        ms>(profile==UBA_IDLE?43200000u:3600000u)) return -EINVAL;
    if (!reserved()) return -ENODEV;
    int fd=open("/dev/mem",O_RDWR|O_SYNC);
    if (fd<0) return -errno;
    void *regs=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0x43d40000);
    void *mem=mmap(NULL,BYTES,PROT_READ,MAP_SHARED,fd,RING);
    close(fd);
    int rc=-ENOMEM;
    if (regs!=MAP_FAILED && mem!=MAP_FAILED) {
        struct uba_pages s;
        rc=uba_pages_init(&s,run,profile==UBA_IDLE,publish,context);
        if (!rc) rc=capture(regs,mem,&s,ms,profile,stop_requested);
    }
    if (regs!=MAP_FAILED) munmap(regs,4096);
    if (mem!=MAP_FAILED) munmap(mem,BYTES);
    return rc;
}
