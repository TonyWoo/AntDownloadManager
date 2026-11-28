#ifndef ANT_PROTO_ED2K_H
#define ANT_PROTO_ED2K_H

#include "common.h"
#include "util/ed2k_link.h"

#define ED2K_BLOCK_SIZE      184320ULL /* 180 KB standard eD2k sub-block */
#define ED2K_MAX_PEERS       64
#define ED2K_MAX_PEER_FAILS  4

/* Pure in-memory exclusive peer lease / cooldown / health tracker (unit-testable) */
typedef struct {
    AntEd2kEndpoint peers[ED2K_MAX_PEERS];
    bool            in_use[ED2K_MAX_PEERS];
    bool            dead[ED2K_MAX_PEERS];
    int             fail_count[ED2K_MAX_PEERS];
    ULONGLONG       cooldown_until[ED2K_MAX_PEERS];
    int             count;
} AntEd2kPeerPool;

void ant_ed2k_pool_init(AntEd2kPeerPool *pool);
bool ant_ed2k_pool_add(AntEd2kPeerPool *pool, const char *host, uint16_t port);

/* Lease an exclusive available peer at timestamp now_ms:
 *   >= 0 : leased peer index (marked in_use)
 *   -1   : temporarily none available (all alive peers busy or cooling down)
 *   -2   : all peers permanently dead (or empty pool) */
int  ant_ed2k_pool_lease(AntEd2kPeerPool *pool, int start_hint, ULONGLONG now_ms);
void ant_ed2k_pool_release(AntEd2kPeerPool *pool, int peer_idx, bool succeeded,
                           bool permanent_nofile, ULONGLONG now_ms);

/* Pure byte-coverage tracker for out-of-order frames inside [block_start, block_start + take).
 * Clamps frame [p_start, p_end) against block bounds and live_end (inclusive), updates cov[],
 * advances *contig_len only across strictly contiguous received bytes, and returns newly covered bytes. */
uint64_t ant_ed2k_cov_apply(uint8_t *cov, uint64_t block_start, uint64_t take,
                            uint64_t live_end_inc, uint64_t p_start, uint64_t p_end,
                            uint64_t *contig_len, uint64_t *out_write_offset, size_t *out_write_len);

#endif /* ANT_PROTO_ED2K_H */
