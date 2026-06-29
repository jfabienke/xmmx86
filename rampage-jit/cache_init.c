/*============================================================================
 * cache_init.c - INIT recognize + lazy seed glue for the caching blob
 *
 * Two entry points the cache_head trampolines call, mirroring the EMS blob's
 * ems_detect_level / ems_autostart split:
 *
 *   cache_detect_board(tier) - the stub's INIT detect-thunk target. I/O-ONLY
 *       board recognition (bd_detect, reused from the board JIT): pure port
 *       round-trips + ROM-signature, no manager state and NO mover, so it is
 *       safe at CONFIG.SYS INIT (the mover hangs the kernel there, ems_head
 *       #64/#66). Returns nonzero iff a board answers, so the stub keeps the
 *       blob resident; with no board the whole blob is reclaimed.
 *
 *   cache_seed() - driven by the resident XMS engine on the FIRST XMS call,
 *       once g_xfer is up and the engine has wired the cache_seam mover pair
 *       and poked the search window. Sizes the board's contiguous linear extent
 *       above the motherboard extended top and stashes base/size for the engine
 *       to splice into the EMB free list as a SLOW extent (fast-first placement
 *       then falls out of the existing address-sorted first-fit).
 *
 * INIT-only recognition + lazy mover-sizing is the reconciliation of the design
 * note's "prober at INIT" (§9) with the lazy-init reality: recognize at INIT
 * over I/O, size lazily over the mover. Lives in the SEPARATE caching blob.
 *============================================================================*/
#if defined(__WATCOMC__)
#include "board.h"
#include "cache_detect.h"
#include "cache_abi.h"

extern struct cache_cfg g_cache_cfg;             /* cache_seam.c (cache_abi.h)    */

/* INIT recognition result, blob-internal. */
const board_descriptor_t *g_cache_bd = 0;        /* board recognized at INIT      */

int cache_detect_board(int tier)
{
    g_cache_bd = bd_detect(tier);
#if defined(CACHE_FORCE_BOARD)
    /* Test override (no real board needed): force the board-found path so the
     * residency footprint and the lazy recognize->probe->register->QueryFree
     * path can be exercised under an emulator. Build the cache blob with
     * -dCACHE_FORCE_BOARD (CACHE_XCFLAGS in build_loadhigh.sh). */
    (void) tier;
    return 1;
#else
    return g_cache_bd != 0;
#endif
}

/* Engine has wired g_cache_cfg.peek/poke and the [base,max] window; size the
 * extent over the borrowed mover and hand size_kb back through the same struct. */
void cache_seed(void)
{
    g_cache_cfg.size_kb = cache_probe_extent(g_cache_cfg.base_kb, g_cache_cfg.max_kb);
}
#endif
