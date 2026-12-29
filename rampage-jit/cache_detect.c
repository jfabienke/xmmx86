/*============================================================================
 * cache_detect.c - extended-configurable ISA RAM-board probe (RAM-board caching)
 *
 * Walk-and-test the linear memory above the motherboard extended top to size the
 * board's RAM, via the cache_mem_* seam (the CPU-dispatched >1 MB mover on the
 * target; an injectable model in tests). The discipline mirrors the EMS
 * provider's bd_count_pages: a block-keyed signature round-trip rejects open bus,
 * and a re-read of the base anchor after every block rejects a board that
 * size-aliases (wraps high writes onto low RAM) instead of floating.
 *
 * Lives in the SEPARATE caching blob -- never resident without a board. See
 * docs/ISA_BOARD_MEMORY.md §6 and test_cache_detect.c.
 *============================================================================*/
#include "cache_detect.h"

/* Block signature: 14-bit unique key in 0x4000..0x7FFF (16384 distinct blocks =
 * 1 GB at 64 KB/block), never 0xFFFF (open bus) and never repeating at 4 MB
 * (block 64 != block 0), so a 4 MB wrapping board is caught by the anchor check. */
static unsigned int sig_for(unsigned long blk)
{
    return (unsigned int)(0x4000u | (unsigned int)(blk & 0x3FFFu));
}

unsigned long cache_probe_extent(unsigned long base_kb, unsigned long max_kb)
{
    unsigned long base   = base_kb * 1024UL;
    unsigned long blocks = max_kb / CACHE_STEP_KB;
    unsigned long i;
    unsigned int  sig0   = sig_for(0);
    unsigned int  orig0;

    if (blocks == 0) return 0;

    /* Non-destructive probe: save & restore probed words so no RAM is clobbered (N2). */
    orig0 = cache_mem_read16(base);
    cache_mem_write16(base, sig0);
    if (cache_mem_read16(base) != sig0) {
        cache_mem_write16(base, orig0);
        return 0;
    }

    for (i = 1; i < blocks; i++) {
        unsigned long a = (base_kb + i * CACHE_STEP_KB) * 1024UL;
        unsigned int  s = sig_for(i);
        unsigned int  orig = cache_mem_read16(a);
        unsigned int  rb, anch;
        cache_mem_write16(a, s);
        rb   = cache_mem_read16(a);
        anch = cache_mem_read16(base);
        cache_mem_write16(a, orig);
        if (rb != s || anch != sig0) break;           /* open bus or alias onto anchor */
    }
    cache_mem_write16(base, orig0);
    return i * CACHE_STEP_KB;                          /* contiguous KB from base_kb */
}

/* Advisory speed classification (RAM-board caching §12). The big sample copies
 * more bytes than the small over the SAME per-call mover path, so big - small
 * cancels the fixed setup and leaves a per-byte slope for each extent; the
 * board/fast slope ratio is then independent of how heavy the borrowed g_xfer
 * path is. Pure arithmetic, kept here (not in the target-only cache_init.c) so
 * the classification is host-tested deterministically -- the actual PIT timing
 * cannot be exercised on a too-fast emulator (slope_fast < CACHE_SLOPE_MIN ->
 * UNKNOWN), so the math is proven in test_cache_detect.c instead. */
unsigned char cache_classify(unsigned int tf_small, unsigned int tf_big,
                             unsigned int tb_small, unsigned int tb_big,
                             unsigned int *ratio_x256)
{
    /* Use 32-bit signed long so 16-bit Watcom int never overflows negative for
     * PIT tick deltas in 32768..65535 on slow 286 ISA boards! */
    long          slope_fast  = (long) tf_big - (long) tf_small;
    long          slope_board = (long) tb_big - (long) tb_small;
    unsigned long ratio;

    if (ratio_x256) *ratio_x256 = 0;

    /* timer too coarse to resolve the fast extent -> decline to classify */
    if (slope_fast < (long) CACHE_SLOPE_MIN) return SPEED_UNKNOWN;
    if (slope_board < 0L) slope_board = 0L;   /* board faster than fast -> clamp to 0 */

    ratio = ((unsigned long) slope_board * 256UL) / (unsigned long) slope_fast;
    if (ratio_x256) *ratio_x256 = (unsigned int)(ratio > 0xFFFFUL ? 0xFFFFUL : ratio);

    if (ratio < 320UL) return SPEED_COMPARABLE;   /* < ~1.25x  */
    if (ratio < 512UL) return SPEED_SLOW;         /* ~1.25-2x  */
    return SPEED_VERYSLOW;                         /* >= ~2x    */
}

/* The cache_mem_* seam is supplied by the link context: test_cache_detect.c
 * injects a bounded board model; cache_seam.c (target) borrows the resident XMS
 * engine's word-mover. cache_detect.c itself stays pure algorithm so it links
 * unchanged into both. */
