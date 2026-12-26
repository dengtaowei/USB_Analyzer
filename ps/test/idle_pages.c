/* Exercise the production page decoder on simulated HP pages. No MMIO. */
#include "uba_pages.h"
#include <stdio.h>
#include <errno.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static int publish(void *arg, const uint8_t *block, size_t size)
{
    return fwrite(block,1,size,(FILE *)arg)==size ? 0 : -EIO;
}

int main(int argc,char **argv)
{
#ifdef _WIN32
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    struct uba_pages s;
    if (uba_pages_init(&s,42,UBA_FORMAT_FILTER,publish,stdout)) return 1;
    s.speed=(argc==2 && argv[1][0]=='f')?1:2;
    for (;;) {
        uint64_t page[UBA_PAGE_BYTES/8];
        for (unsigned i=0;i<UBA_PAGE_BYTES/8;i++) {
            unsigned long long w;
            if (scanf("%llx",&w)!=1) return 2;
            page[i]=w;
        }
        int rc=uba_pages_feed(&s,page);
        if (rc<0) return 3;
        if (rc==1) {
            char extra;
            if (scanf(" %c",&extra)==1) return 4;
            if (uba_pages_finish(&s,s.seq-1,s.filtered,s.gaps)) return 5;
            fprintf(stderr,"seen=%llu filtered=%llu dropped=%llu\n",
                (unsigned long long)(s.seq-1),(unsigned long long)s.filtered,
                (unsigned long long)s.gaps);
            return 0;
        }
    }
}
