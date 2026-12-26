#include "uba_policy.h"
#include <errno.h>
#include <string.h>

enum { PREFIX=UBA_FILTER_WORDS+UBA_OPTIONS_WORDS, PROGRAM_WORDS=UBA_STEPS*UBA_STEP_WORDS };
int uba_policy_begin(volatile uint32_t *r,struct uba_pending *p,const struct uba_request *base,
                     const struct uba_request *edit,int locked)
{
    if(r[UBA_WATCH_ID]!=0x45565432) return -ENOTSUP;
    if(p->request || p->error) return -EBUSY;
    const struct uba_request *req=edit?edit:base;
    if(edit) {
        if(locked || (r[UBA_RESULT+14]&1)) p->error=EBUSY;
        else if(!base->extended || !edit->extended || edit->profile!=UBA_FILTER ||
                edit->run!=base->run || edit->ms!=base->ms || uba_validate_request(edit) ||
                uba_watch_armed(base->bank)!=uba_watch_armed(edit->bank) ||
                memcmp(base->bank,edit->bank,PREFIX*sizeof(uint32_t))) p->error=EINVAL;
        if(p->error) return 0;
    }
    uint32_t id=r[UBA_ACK]+1;
    p->request=id?id:1;
    uint64_t ticks=req->bank[1]==UINT32_MAX?0:req->bank[1]*60000ULL;
    volatile uint32_t *shadow=r+UBA_PROGRAM;
    for(unsigned i=0;i<PROGRAM_WORDS;i++) shadow[i]=req->extended?req->bank[PREFIX+i]:0;
    shadow[PROGRAM_WORDS]=(uint32_t)ticks;
    shadow[PROGRAM_WORDS+1]=(req->extended?(req->bank[20]&15):0) |
        (req->bank[1]!=UINT32_MAX?16:0) | (edit?1u<<UBA_EDIT_BIT:0);
    shadow[PROGRAM_WORDS+2]=req->extended?req->bank[21]:0;
    shadow[PROGRAM_WORDS+3]=ticks>>32;
    __sync_synchronize();
    r[UBA_ACK]=p->request;
    __sync_synchronize();
    return 0;
}

int uba_policy_poll(volatile uint32_t *r,struct uba_pending *p,struct uba_reply *out)
{
    if(!p->error && (!p->request || r[UBA_ACK]!=p->request)) return 0;
    __sync_synchronize();
    out->generation=r[UBA_APPLIED];
    out->error=p->error?p->error:(p->request==out->generation?0:EBUSY);
    out->tick=((uint64_t)r[UBA_RESULT+15]<<16)|(r[UBA_RESULT+14]>>16);
    *p=(struct uba_pending){0};
    return 1;
}
