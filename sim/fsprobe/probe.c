/* Local, read-only dump of the diagnostic aperture. All reads are aligned
 * single words. The registered BRAM output is primed by the first read. */
#define _FILE_OFFSET_BITS 64
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    (void)argv;
    int fd=open("/dev/mem",O_RDONLY|O_SYNC);
    if(fd<0) return 1;
    volatile uint32_t *regs=mmap(NULL,0x4000,PROT_READ,MAP_SHARED,fd,0x43d40000);
    if(regs==MAP_FAILED || regs[15]!=0x50524231) return 2;
    volatile uint32_t *stats=regs+0x300/4, *ram=regs+0x2000/4;
    unsigned snap=stats[0], hit=(snap>>11)&2047;
    printf("PRB %08x %08x %08x %08x %08x",regs[6],regs[2],regs[8],regs[9],snap);
    for(int i=1;i<8;i++) printf(" %u",stats[i]);
    puts("");
    if(argc==1) return 0;
    if(!(snap & (1<<23)) || ((hit+513)&2047)!=(snap&2047)) return 3;
    unsigned w[2048];
    for(unsigned i=0;i<2048;i++){
        unsigned j=(i+hit+513)&2047;
        (void)ram[j];
        __sync_synchronize();
        w[i]=ram[j];
    }
    if(snap!=stats[0] || !(w[1535]&(1<<27))) return 4;
    unsigned col=0;
    for(unsigned i=0,k;i<2048;i=k){
        for(k=i+1;k<2048 && w[k]==w[i];k++){}
        if(!col) printf("T ");
        printf("%x.%x",k-i,w[i]);
        col=(col+1)%6;
        putchar(col?' ':'\n');
    }
    if(col) putchar('\n');
    puts("ENDPRB");
    return 0;
}
