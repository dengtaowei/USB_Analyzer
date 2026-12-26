#ifndef UBA_LIVE_H
#define UBA_LIVE_H
#include "uba_capture.h"
enum uba_control { UBA_CONTINUE, UBA_REQUEST_STOP, UBA_REQUEST_EDIT };
typedef int (*uba_stop_fn)(void *context, uint64_t run,struct uba_request *edit);
int uba_live_request(const struct uba_request *, uba_block_fn publish,
             void *context, uba_stop_fn stop_requested);
#endif
