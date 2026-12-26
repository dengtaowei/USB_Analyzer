/* Parse wire messages without an FPGA or a USB transport. */
#include "uba_capture.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    /* SETUP GET_DESCRIPTOR trigger, 1000 ms post time. */
    uint8_t b[88]={'F','I','L','T',0x10,0x27,0,0,1,0,0,0,2,0,0,0,
                   4,0,0,0, 0xe8,3,0,0,
                   1,0,0,0xe2, 8,0x40,0,0, 0x80,6,0,0, 255,255,0,0};
    struct uba_request req;
    assert(uba_decode_command(b,16,&req)==UBA_UNKNOWN);
    assert(uba_decode_command(b,87,&req)==UBA_UNKNOWN);
    assert(uba_decode_command(b,sizeof(b),&req)==UBA_START);
    assert(req.profile==UBA_FILTER && req.run==0x200000001ULL && req.ms==10000);
    assert(!req.fs && uba_capture_format(req.profile)==UBA_FORMAT_FILTER);
    b[7]|=0x80;
    assert(uba_decode_command(b,sizeof(b),&req)==UBA_START && req.fs && req.ms==10000);
    b[7]&=0x7f;
    assert(req.bank[0]==4 && req.bank[1]==1000 && req.bank[2]==0xe2000001u);
    assert(!uba_validate_request(&req));
    req.bank[3]|=7u<<22; /* 2-byte compare would include CRC */
    assert(uba_validate_request(&req)==-EINVAL);
    req.bank[2]=0x42800001u; /* never slice EP0 */
    req.bank[3]=(1024u<<11)|64u;
    assert(uba_validate_request(&req)==-EINVAL);
    req.bank[2]=0x42800002u;
    assert(uba_validate_request(&req)==-EINVAL); /* no trigger for post_ms */
    req.bank[1]=UINT32_MAX;
    assert(!uba_validate_request(&req));
    req.bank[17]=1;
    assert(uba_validate_request(&req)==-EINVAL);
    req.bank[17]=0;
    req.bank[3]--;
    assert(uba_validate_request(&req)==-EINVAL);
    memset(req.bank+2,0,sizeof(req.bank)-8);
    req.ms=43200000;
    for (unsigned i=1;i<=15;i++) {
        req.bank[0]=i;
        assert(!uba_validate_request(&req));
    }
    req.bank[0]=0;
    assert(uba_validate_request(&req)==-EINVAL);
    req.bank[0]=0x801;
    assert(uba_validate_request(&req)==-EINVAL);
    memcpy(b,"REC1",4);
    assert(uba_decode_command(b,88,&req)==UBA_UNKNOWN);
    assert(uba_decode_command(b,16,&req)==UBA_START && req.profile==UBA_RAW);
    assert(uba_capture_format(req.profile)==UBA_FORMAT_RAW && !uba_validate_request(&req));
    b[7]|=0x80;
    assert(uba_decode_command(b,16,&req)==UBA_START && req.fs && req.ms==10000 && !uba_validate_request(&req));
    b[7]&=0x7f;
    req.ms=43200000;
    assert(uba_validate_request(&req)==-EINVAL);
    memcpy(b,"TST1",4);
    assert(uba_decode_command(b,16,&req)==UBA_START && req.profile==UBA_TEST);
    memcpy(b,"STOP",4);
    assert(uba_decode_command(b,16,&req)==UBA_STOP && req.run==0x200000001ULL);
    memcpy(b,"CAP2",4);
    assert(uba_decode_command(b,16,&req)==UBA_QUERY);
    puts("PS capture contract PASS");
    return 0;
}
