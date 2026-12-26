/* Framed, ordered stream only. No USB endpoint, socket or packet parsing here. */
#include "uba_tx.h"
#include "uba_contract.h"
#include <errno.h>
#include <limits.h>

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t le64(const uint8_t *p)
{
    return le32(p) | ((uint64_t)le32(p + 4) << 32);
}

int uba_begin(struct uba_tx *tx, const uint8_t *block, size_t size)
{
    if (!tx || !block || size < UBA_HEADER || size > UBA_MAX_BLOCK)
        return -EINVAL;
    if (tx->block || tx->finished)
        return -EBUSY;
    /* CRC and record validation are done at the receiver. Check envelope only. */
    unsigned version = block[4];
    if ((version != 1 && version != 2) ||
        le32(block) != (version == 1 ? 0x31414255u : 0x32414255u) ||
        le32(block+4) != (0x00400000u | version) ||
        le32(block+32) != size-UBA_HEADER || (size & 7u) ||
        !le64(block+24) || (le32(block+56) & ~(3u<<UBA_BLOCK_SPEED_SHIFT)) > 1u ||
        (le32(block+56)>>UBA_BLOCK_SPEED_SHIFT)>2u)
        return -EBADMSG;
    unsigned speed = le32(block+56)>>UBA_BLOCK_SPEED_SHIFT;
    uint64_t run = le64(block+8), seq = le64(block+16), hz = le64(block+24);
    if (seq < tx->next || seq == UINT64_MAX ||
        (tx->hz && (run != tx->run || tx->hz != hz || tx->version != version || tx->speed != speed)))
        return -EPROTO;
    tx->block = block;
    tx->size = size;
    tx->sent = 0;
    tx->run = run;
    tx->hz = hz;
    tx->version = version;
    tx->speed = speed;
    return 0;
}

int uba_pump(struct uba_tx *tx, uba_write_fn write_bytes, void *sink)
{
    if (!tx || !tx->block || !write_bytes)
        return -EINVAL;
    size_t left = tx->size - tx->sent;
    int n = write_bytes(sink, tx->block + tx->sent, left);
    if (n == -EAGAIN || n == -EINTR)
        return 0;
    if (n < 0)
        return n;
    if (n == 0 || (size_t)n > left)
        return -EIO;
    tx->sent += (size_t)n;
    if (tx->sent < tx->size)
        return 0;
    tx->next = le64(tx->block + 16) + 1;
    tx->finished = (le32(tx->block + 56) & 1u) != 0;
    tx->block = NULL;
    return 1;
}
