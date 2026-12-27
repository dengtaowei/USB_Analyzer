#ifndef UBA_PAGES_H
#define UBA_PAGES_H
#include "uba_tx.h"

enum { UBA_PAGE_BYTES=4096 };
enum uba_format { UBA_FORMAT_RAW, UBA_FORMAT_FILTER };
/* A sink must consume the entire block before returning zero, or return a
 * negative errno. Never retain block pointers. NULL,0 denotes a heartbeat. */
typedef int (*uba_block_fn)(void *context, const uint8_t *block, size_t size);
enum record_kind { PACKET=0, GAP=1, SPAN=3, MARK=5, PAIR=7 };
struct uba_pages;
typedef int (*uba_keep_fn)(struct uba_pages *,enum record_kind,unsigned,uint64_t);
struct uba_pages {
    uint8_t buf[UBA_MAX_BLOCK], data[2048];
    uint32_t table[256], used, records, len;
    uint64_t run, block, first, seq, tick, last, gaps;
    enum uba_format format;
    unsigned speed, trigger_id, awaiting_token;
    unsigned span_phase, span_pipes, pair_phase, terminal, closed;
    uint64_t span_end, filtered;
    uba_block_fn publish;
    void *context;
    void *policy;
    uba_keep_fn keep;
    uint64_t output_seq;
};

/* One caller-owned instance per run. Discard on any error.
 * feed returns 0 for another page, 1 at the terminal, negative on error.
 * finish publishes LAST only after validating the hardware snapshots. */
int uba_pages_init(struct uba_pages *, uint64_t run, enum uba_format, uba_block_fn, void *);
int uba_pages_feed(struct uba_pages *, const uint64_t page[UBA_PAGE_BYTES/8]);
int uba_emit(struct uba_pages *,enum record_kind,unsigned,uint64_t,uint64_t,const void *,unsigned);
int uba_pages_flush(struct uba_pages *);
int uba_pages_finish(struct uba_pages *, uint64_t seen, uint64_t filtered, uint32_t lost);
#endif
