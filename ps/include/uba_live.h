#ifndef UBA_LIVE_H
#define UBA_LIVE_H
#include "uba_pages.h"
enum { UBA_RAW=0, UBA_TEST=1, UBA_IDLE=2 };
typedef int (*uba_stop_fn)(void *context, uint64_t run);
int uba_live(uint64_t run, uint32_t duration_ms, int profile, uba_block_fn publish,
             void *context, uba_stop_fn stop_requested);
#endif
