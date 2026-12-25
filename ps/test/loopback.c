/* Exercise the same ownership and backpressure contract as the board adapter.
 * Input and output are pipes, so no physical board is needed. */
#include "uba_tx.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>

static int send_chunk(void *ctx, const uint8_t *bytes, size_t n)
{
    unsigned *calls = ctx;
    if ((*calls)++ % 4 == 0)
        return -EAGAIN;
    if (n > 317)
        n = 317;
    return fwrite(bytes, 1, n, stdout) == n ? (int)n : -EIO;
}

int main(void)
{
    static uint8_t buf[UBA_MAX_BLOCK];
    struct uba_tx tx = {0};
    unsigned calls = 0;
    assert(uba_begin(&tx, buf, 64) == -EBADMSG);
    while (!tx.finished) {
        if (fread(buf, 1, UBA_HEADER, stdin) != UBA_HEADER)
            return 1;
        size_t n = (size_t)buf[32] | ((size_t)buf[33] << 8);
        if (n > sizeof buf - UBA_HEADER ||
            fread(buf + UBA_HEADER, 1, n, stdin) != n ||
            uba_begin(&tx, buf, UBA_HEADER + n) != 0)
            return 2;
        assert(uba_begin(&tx, buf, UBA_HEADER+n) == -EBUSY);
        int rc;
        do {
            rc = uba_pump(&tx, send_chunk, &calls);
        } while (!rc);
        if (rc < 0)
            return 3;
    }
    return getchar() == EOF && !fflush(stdout) ? 0 : 4;
}
