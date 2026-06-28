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

/* INIT recognition result + lazy-seed I/O, in the blob's own DGROUP. */
const board_descriptor_t *g_cache_bd      = 0;   /* board recognized at INIT      */
unsigned long             g_cache_base_kb = 0;   /* engine-poked search base (KB)  */
unsigned long             g_cache_max_kb  = 0;   /* engine-poked search bound (KB) */
unsigned long             g_cache_size_kb = 0;   /* probed slow-extent size (KB)   */

int cache_detect_board(int tier)
{
    g_cache_bd = bd_detect(tier);
    return g_cache_bd != 0;
}

void cache_seed(void)
{
    g_cache_size_kb = cache_probe_extent(g_cache_base_kb, g_cache_max_kb);
}
#endif
