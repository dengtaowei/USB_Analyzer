#ifndef UBA_STATS_H
#define UBA_STATS_H
#include "uba_pages.h"

struct uba_stats;
struct uba_counters {
    uint64_t packets,bytes,data,nak,stall,errors,shortest,longest;
    uint32_t lengths[6],intervals[6];
};
struct uba_monitor {
    unsigned period_uf;
    uint64_t retries,toggles,missed;
};
typedef int (*uba_report_fn)(void *,uint64_t,unsigned,const struct uba_counters *,const struct uba_monitor *);
struct uba_stats *uba_stats_new(uint32_t options,unsigned fs);
void uba_stats_accept(struct uba_stats *,enum record_kind,const uint8_t *,unsigned,uint64_t,unsigned);
int uba_stats_report(struct uba_stats *,uint64_t,uba_report_fn,void *);
#endif
