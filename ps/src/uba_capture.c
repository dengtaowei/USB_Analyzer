/* Wire command grammar and request invariants. No Linux, MMIO or FunctionFS. */
#include "uba_capture.h"
#include <string.h>
#include <errno.h>

static uint32_t read32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}

enum uba_op uba_decode_command(const uint8_t *b, size_t size, struct uba_request *out)
{
    if (!b || !out || (size!=16 && size!=16+4*UBA_FILTER_WORDS && size!=16+4*UBA_BANK_WORDS)) return UBA_UNKNOWN;
    *out=(struct uba_request){.ms=read32(b+4), .run=read32(b+8) | (uint64_t)read32(b+12)<<32};
    if (size!=16) {
        out->extended=size>16+4*UBA_FILTER_WORDS;
        if (memcmp(b,"FILT",4) && (!out->extended || memcmp(b,"EDIT",4))) return UBA_UNKNOWN;
        out->profile=UBA_FILTER;
        for (unsigned i=0;i<(size-16)/4;i++) out->bank[i]=read32(b+16+4*i);
        if (!memcmp(b,"EDIT",4)) return UBA_UPDATE;
    } else if (!memcmp(b,"CAP2",4)) return UBA_QUERY;
    else if (!memcmp(b,"STOP",4)) return UBA_STOP;
    else if (!memcmp(b,"REC1",4)) out->profile=UBA_RAW;
    else if (!memcmp(b,"TST1",4)) out->profile=UBA_TEST;
    else return UBA_UNKNOWN;
    // Start options are orthogonal to RAW/FILTER. EDIT cannot switch the PHY.
    out->fs=out->ms>>UBA_START_FS_BIT;
    out->ms&=~(1u<<UBA_START_FS_BIT);
    return UBA_START;
}

enum uba_format uba_capture_format(enum uba_profile profile)
{
    return profile==UBA_FILTER ? UBA_FORMAT_FILTER : UBA_FORMAT_RAW;
}

int uba_watch_armed(const uint32_t *bank)
{
    const uint32_t *p=bank+UBA_FILTER_WORDS+UBA_OPTIONS_WORDS;
    for(unsigned i=0;i<UBA_STEPS;i++,p+=UBA_STEP_WORDS)
        if((p[0]&64) || (p[1]&2097152)) return 1;
    return 0;
}

static int validate_steps(const uint32_t *bank, int *armed, int *used)
{
    uint32_t pre=bank[18], period=bank[19], opts=bank[20];
    if((opts>>31) && (!period || !((opts>>9)&127) || !((opts>>16)&15))) return -EINVAL;
    if ((opts&((opts>>31)?240u:~271u)) || !bank[21] || period>43200000 || (period && period<10) ||
        ((opts&256) && (!period || pre!=UINT32_MAX))) return -EINVAL;
    unsigned count=0;
    int trigger=uba_watch_armed(bank);
    const uint32_t *steps=bank+UBA_FILTER_WORDS+UBA_OPTIONS_WORDS;
    for (int i=0;i<UBA_STEPS;i++) if (steps[UBA_STEP_WORDS*i]) count++;
    for (unsigned i=0;i<UBA_STEPS;i++) {
        const uint32_t *p=steps+UBA_STEP_WORDS*i;
        if (i>=count) {
            for (unsigned j=0;j<UBA_STEP_WORDS;j++) if (p[j]) return -EINVAL;
            continue;
        }
        uint32_t k=p[0], c=p[1], event=k&31, hi=p[2]>>11;
        if (!event || event>UBA_EVENT_COUNT || k>>31 || ((k>>21)&7)>4 ||
            c>>23 || !(c&65535) || ((c>>16)&3)>=count || ((c>>18)&3)>=count ||
            (c>>20 && !p[5]) || (p[2]&2047)>hi || hi>1024 || (p[4] && p[3]>p[4]) ||
            p[6]>>22 || (p[7]&~p[8]) || (p[9]&~p[10]) ||
            (((k&128)||(c&4194304)) && !(opts&4)) || (event==UBA_EV_GPIO && !(opts&1)) ||
            (event==UBA_EV_SILENCE && !p[5]) || ((k>>30) && (!p[8] || !p[10]))) return -EINVAL;
        unsigned dir=(k>>21)&7;
        if((!p[8] && p[10]) || (event==UBA_EV_SILENCE && ((k&224) || (c&65535)!=1 || p[3] || p[4])) ||
           ((event==UBA_EV_TOGGLE || event==UBA_EV_RETRY) && ((dir!=1 && dir!=2) || (k&0x108000)!=0x108000 || !(k&0xf0000))) ||
           (((1u<<event)&UBA_BUS_EVENTS) && (k&0xffff00)) ||
           ((p[8] || p[2]!=(1024u<<11)) && !((1u<<event)&UBA_PAYLOAD_EVENTS)))
            return -EINVAL;
        if(event==UBA_EV_SETUP && hi>8) hi=8;
        for(unsigned w=0;w<2;w++) {
            unsigned off=(p[6]>>(w*10))&1023, n=0;
            for(uint32_t m=p[8+2*w];m;m>>=8) n++;
            if (off+n>hi || (!n && (off || ((p[6]>>(20+w))&1)))) return -EINVAL;
        }
    }
    if ((trigger && *armed) || (pre!=UINT32_MAX && (pre>43200000 || !(trigger || *armed)))) return -EINVAL;
    if ((period && pre!=UINT32_MAX) || ((opts&256) && *armed)) return -EINVAL;
    *armed|=trigger;
    *used|=period!=0 || count!=0;
    return 0;
}

static int validate_rules(const uint32_t *cfg, unsigned extended)
{
    /* Global options followed by zero to four contiguous, ordered slots. */
    if (cfg[0]>>(UBA_POLL_SHIFT+2)) return -EINVAL;
    // STAT requires individual observations for its own independent windows.
    if ((cfg[0]>>UBA_POLL_SHIFT) && (!(cfg[0]&12) || (extended && cfg[19]))) return -EINVAL;
    int used=0, armed=0;
    for (int i=0;i<4;i++) {
        const uint32_t *r=cfg+2+i*4;
        unsigned action=(r[0]>>29)&3, ep=r[0]&65535, setup=r[0]>>31;
        unsigned dir=(r[0]>>23)&3, pid=(r[0]>>25)&15;
        unsigned lo=r[1]&2047, hi=(r[1]>>11)&2047, off=r[1]>>22;
        if (!action) {
            if (r[0] || r[1] || r[2] || r[3]) return -EINVAL;
            continue;
        }
        if (i!=used || !ep || !pid || lo>hi || hi>1024 || (r[2]&~r[3])) return -EINVAL;
        if (setup ? (dir || ep!=1 || pid!=1 || lo!=8 || hi!=8) : !dir) return -EINVAL;
        if (action==2 && ((ep&1) || lo<64)) return -EINVAL;
        if (action==3) armed=1;
        unsigned bytes=0;
        for (uint32_t mask=r[3];mask;mask>>=8) ++bytes;
        if (bytes ? off+bytes>hi : off!=0) return -EINVAL;
        ++used;
    }
    if (extended && validate_steps(cfg,&armed,&used)) return -EINVAL;
    if ((!used && !(cfg[0]&15)) || (cfg[1]!=UINT32_MAX && (!armed || cfg[1]>43200000u))) return -EINVAL;
    return 0;
}

int uba_validate_request(const struct uba_request *req)
{
    if (!req || !req->run || req->ms<100 || req->fs>1 || (req->fs && req->profile==UBA_TEST)) return -EINVAL;
    const uint32_t *cfg=req->bank;
    // period_uf is always in 125 us units. FS periods use whole frames.
    if (req->fs && req->extended && (cfg[20]>>31) && ((cfg[20]>>21)&7)) return -EINVAL;
    if (req->profile==UBA_FILTER)
        return req->ms>43200000u ? -EINVAL : validate_rules(cfg,req->extended);
    if ((req->profile!=UBA_RAW && req->profile!=UBA_TEST) || req->ms>3600000u)
        return -EINVAL;
    for (int i=0;i<UBA_BANK_WORDS;i++) if (cfg[i]) return -EINVAL;
    return 0;
}
