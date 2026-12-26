#ifndef UBA_POLICY_H
#define UBA_POLICY_H
#include "uba_capture.h"

enum { UBA_PROGRAM=64, UBA_ACK=112, UBA_WATCH_ID, UBA_APPLIED, UBA_RESULT=128 };
struct uba_pending { uint32_t request, error; };
struct uba_reply { uint32_t generation, error; uint64_t tick; };

/* The caller owns one mailbox and continues draining DMA while it is busy.
 * An acknowledged edit may leave the active program unchanged. */
int uba_policy_begin(volatile uint32_t *,struct uba_pending *,const struct uba_request *base,
                     const struct uba_request *edit,int locked);
int uba_policy_poll(volatile uint32_t *,struct uba_pending *,struct uba_reply *);
#endif
