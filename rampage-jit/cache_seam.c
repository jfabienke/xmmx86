/*============================================================================
 * cache_seam.c - target memory seam for the caching blob's >1 MB prober
 *
 * The caching blob carries NO mover of its own (no gxfer/LOADALL/unreal): it
 * borrows the resident XMS engine's CPU-dispatched word-mover through a
 * far-function-pointer pair the engine wires before it drives the lazy seed
 * (i.e. after g_xfer is up -- the mover is unsafe at CONFIG.SYS INIT, ems_head
 * #64/#66). Keeping the mover out of the blob keeps it tiny and tier-agnostic:
 * one 286-safe blob serves tier 1 (LOADALL) and tier 2 (unreal) alike, since
 * it calls whichever mover the engine already selected for the detected CPU.
 *
 * Until the engine wires the pair, reads return open bus (0xFFFF) and writes
 * are discarded, so cache_probe_extent safely concludes "no board" and the blob
 * never pokes >1 MB on its own. Host tests inject their own cache_mem_*.
 *
 * Lives in the SEPARATE caching blob -- never resident without a board.
 *============================================================================*/
#if defined(__WATCOMC__)
#include "cache_detect.h"
#include "cache_abi.h"

/* The single cross-blob ABI struct (cache_abi.h). cache_head.asm publishes its
 * offset at the blob's CACHE_OFF_CFGPTR slot so the engine can find it without a
 * fixed data offset. peek/poke are FAR pointers to the engine's word-mover
 * thunks (the engine and this blob are distinct base-0 segments); until the
 * engine wires them, reads return open bus and writes are discarded, so the
 * prober safely concludes "no board" and the blob never pokes >1 MB on its own. */
struct cache_cfg g_cache_cfg = { 0 };

unsigned int cache_mem_read16(unsigned long phys)
{
    return g_cache_cfg.peek ? g_cache_cfg.peek(phys) : 0xFFFFu;   /* unwired -> open bus */
}
void cache_mem_write16(unsigned long phys, unsigned int val)
{
    if (g_cache_cfg.poke) g_cache_cfg.poke(phys, val);            /* unwired -> discard  */
}
#endif
