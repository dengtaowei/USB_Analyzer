#ifndef UBA_WINDOW_H
#define UBA_WINDOW_H
#include "uba_capture.h"
struct uba_window;
int uba_bus_event(struct uba_pages *,const uint32_t words[4]);
int uba_window_update(struct uba_pages *,unsigned generation,uint64_t tick,unsigned err);
int uba_window_open(struct uba_pages *,const struct uba_request *,unsigned capacity);
int uba_window_event(struct uba_pages *,const uint32_t status[16],unsigned generation,int final);
void uba_window_close(struct uba_pages *);
#endif
