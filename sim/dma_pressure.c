/* ARM bench test only. Hold the first committed block until the DMA ring
 * fills. Check the subsequent synthetic stream against the 256-tick period. */
#define _GNU_SOURCE
#include "uba_live.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

struct check {
    unsigned long long first, previous, samples, lost, pending;
    unsigned gaps, blocks;
};
static uint64_t get(const uint8_t *p,int n)
{
    uint64_t v=0;
    memcpy(&v,p,n);
    return v;
}
static int slow(void *arg,const uint8_t *p,size_t n)
{
    struct check *stats=arg;
    if (!n) return 0;
    if (!stats->blocks++) {
        puts("holding synthetic consumer for 19 seconds");
        fflush(stdout);
        sleep(19);
    }
    if (n<64 || get(p+32,4)!=n-64) return -EPROTO;
    size_t at=64;
    while (at<n) {
        if (n-at<24) return -EPROTO;
        const uint8_t *r=p+at;
        unsigned size=get(r+20,2);
        uint64_t tick=get(r,8);
        if (size>n-at-24 || get(r+8,8)!=stats->samples+stats->lost+1) return -EPROTO;
        if (r[16]==1) {
            char msg[64]={0};
            unsigned missing;
            if (size>=sizeof(msg)) return -EPROTO;
            memcpy(msg,r+24,size);
            if (sscanf(msg,"fifo lost %u packets",&missing)!=1 || !missing) return -EPROTO;
            stats->pending+=missing;
            stats->lost+=missing;
            stats->gaps++;
        } else {
            if (r[16]!=0 || size!=1 || r[24]!=0xd2) return -EBADMSG;
            if (!stats->samples) stats->first=tick;
            else if (tick-stats->previous!=256*(stats->pending+1)) return -EBADMSG;
            stats->pending=0;
            stats->previous=tick;
            stats->samples++;
        }
        at+=24+((size+7)&~7u);
    }
    return 0;
}
int main(void)
{
    struct check stats={0};
    int rc=uba_live(206,25000,UBA_TEST,slow,&stats,NULL);
    printf("rc=%d received=%llu dropped=%llu gaps=%u pending=%llu expected=%llu\n",
           rc,stats.samples,stats.lost,stats.gaps,stats.pending,
           (stats.previous-stats.first)/256+1);
    if (rc || !stats.lost || !stats.gaps || stats.pending ||
        stats.samples+stats.lost!=(stats.previous-stats.first)/256+1) return 1;
    puts("PRESSURE PASS");
    return 0;
}
