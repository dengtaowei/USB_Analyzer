/* Freeze in the serial control plane before reading. Snapshot only, no DMA. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "uba_tx.h"
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Requires a little-endian target
#endif

enum { WORDS = 16384 };
static uint32_t raw[WORDS*2];
static uint8_t block[UBA_MAX_BLOCK], payload[WORDS];
static unsigned pos = UBA_HEADER;
static uint64_t run, index_no, seq = 1, first = 1;
static FILE *out;

static void put(unsigned off, uint64_t value, unsigned size)
{
    memcpy(block+off, &value, size);
}

static void seal(int last)
{
    memcpy(block, "UBA1\1\0\100\0", 8);
    put(8, run, 8);
    put(16, index_no++, 8);
    put(24, 60000000, 8);
    put(32, pos-UBA_HEADER, 4);
    put(36, seq-first, 4);
    put(40, first, 8);
    put(48, seq-1, 8);
    put(56, last, 4);
    uint32_t crc = ~0u;
    for (unsigned i=0; i<pos; i++) {
        if (i>=60 && i<64) continue;
        crc ^= block[i];
        for (unsigned k=0; k<8; k++)
            crc = (crc>>1) ^ (0xedb88320u & -(crc&1u));
    }
    put(60, ~crc, 4);
    if (fwrite(block, 1, pos, out) != pos) exit(5);
    pos = UBA_HEADER;
    first = seq;
}

static void emit(uint64_t start, unsigned n, unsigned err, unsigned kind)
{
    unsigned padded = (n+7u)&~7u;
    if (pos+24+padded > UBA_MAX_BLOCK) seal(0);
    memset(block+pos, 0, 24+padded);
    put(pos, start, 8);
    put(pos+8, seq++, 8);
    put(pos+16, kind, 1);
    put(pos+17, kind ? 0 : 2, 1);
    put(pos+18, err, 2);
    put(pos+20, n, 2);
    memcpy(block+pos+24, payload, n);
    pos += 24+padded;
}

static unsigned read_bram(void)
{
    int fd = open("/dev/mem", O_RDONLY|O_SYNC);
    if (fd<0) return 0;
    volatile const uint32_t *p = mmap(NULL, 0x40000, PROT_READ, MAP_SHARED, fd, 0x43d40000);
    close(fd);
    if (p==MAP_FAILED) return 0;
    if (p[0]!=0x55414e31 || (p[7]!=0x30000001 && p[7]!=0x30000002 && p[7]!=0x30000003) ||
        p[1]!=0 || (p[2]&~12u)!=0x00488801 || p[3]!=0x00040424) return 0;
    uint32_t count = p[4];
    unsigned n = count&0x7fff;
    if (!n || n>WORDS) return 0;
    /* The legacy GP0 slave accepts aligned, single-word reads only. */
    for (unsigned i=0; i<2*n; i++) raw[i]=p[0x8000+i];
    for (unsigned i=0; i<2*n; i++) if (raw[i]!=p[0x8000+i]) return 0;
    if (p[1]!=0 || p[4]!=count || (p[2]&~12u)!=0x00488801) return 0;
    munmap((void *)p, 0x40000);
    unsigned ends = 0;
    for (unsigned i=0; i<n; i++) ends += !!(raw[i*2]&0x200);
    return ends==(count>>16) ? n : 0;
}

int main(int argc, char **argv)
{
    if (argc!=4) {
        fprintf(stderr,"usage: uan-snapshot RUN --frozen-hs|INPUT.bin OUTPUT.uba\n");
        return 2;
    }
    char *end;
    run = strtoull(argv[1], &end, 10);
    if (*end || !run || argv[1][0]=='-') return 2;
    unsigned words;
    if (!strcmp(argv[2], "--frozen-hs")) words=read_bram();
    else {
        FILE *in = fopen(argv[2],"rb");
        if (!in) return 2;
        size_t size = fread(raw,1,sizeof(raw),in);
        if (size%8 || fgetc(in)!=EOF || ferror(in)) return 2;
        fclose(in);
        words = size/8;
    }
    if (!words) { fprintf(stderr,"no stable frozen HS data\n"); return 3; }
    out = fopen(argv[3],"wbx");
    if (!out) { perror("snapshot"); return 4; }
    uint64_t tick=0, start=0;
    uint32_t previous=raw[1];
    unsigned n=0, err=0;
    for (unsigned i=0; i<words; i++) {
        uint32_t f=raw[2*i], stamp=raw[2*i+1];
        tick += (uint32_t)(stamp-previous);
        previous=stamp;
        if ((f&~0x7ffu) || (!!(f&0x100) != !n) || ((f&0x200) && !n)) return 6;
        if (!n) start=tick;
        err |= !!(f&0x400);
        if (f&0x200) {
            emit(start,n,err,0);
            n=err=0;
        } else payload[n++]=(uint8_t)f;
    }
    if (n) {
        int len=snprintf((char *)payload,sizeof(payload),"no end marker, %u bytes",n);
        emit(start,(unsigned)len,0,4);
    }
    seal(1);
    if (fclose(out)) return 5;
    printf("words=%u packets=%u truncated=%u full=%u\n",words,
           (unsigned)(seq-1-!!n),!!n,words==WORDS);
    return 0;
}
