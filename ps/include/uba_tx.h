#ifndef UBA_TX_H
#define UBA_TX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { UBA_HEADER = 64, UBA_MAX_BLOCK = 65536 };

/* Return a consumed byte count or a negative errno. Never retain the pointer
 * past return. A future async transport must hold its own DMA slot reference. */
typedef int (*uba_write_fn)(void *sink, const uint8_t *bytes, size_t size);

struct uba_tx {
    const uint8_t *block;
    size_t size;
    size_t sent;
    uint64_t run;
    uint64_t next;
    uint64_t hz;
    bool finished;
    unsigned version,speed;
};

/* Zero-initialize once per run. Caller owns block storage until pump returns 1.
 * A fatal transport error needs explicit teardown. Do not resume on a new pipe
 * halfway through a block. */
int uba_begin(struct uba_tx *tx, const uint8_t *block, size_t size);
int uba_pump(struct uba_tx *tx, uba_write_fn write_bytes, void *sink);

#endif
