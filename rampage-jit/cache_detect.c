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

/* Block signature: the 0x4000..0x7F7F band -- never 0xFFFF (open bus) and, for
 * block n>0, never block 0's signature, so an alias onto the anchor is visible. */
static unsigned int sig_for(unsigned long blk)
{
    return (unsigned int)(0x4000u | ((unsigned int)(blk & 0x3FUL) * 0x0101u));
}

unsigned long cache_probe_extent(unsigned long base_kb, unsigned long max_kb)
{
    unsigned long base   = base_kb * 1024UL;
    unsigned long blocks = max_kb / CACHE_STEP_KB;
    unsigned long i;
    unsigned int  sig0   = sig_for(0);

    if (blocks == 0) return 0;

    /* the base block must itself be real RAM, else there is no board here */
    cache_mem_write16(base, sig0);
    if (cache_mem_read16(base) != sig0) return 0;

    for (i = 1; i < blocks; i++) {
        unsigned long a = (base_kb + i * CACHE_STEP_KB) * 1024UL;
        unsigned int  s = sig_for(i);
        cache_mem_write16(a, s);
        if (cache_mem_read16(a) != s)       break;   /* open bus -> end of board    */
        if (cache_mem_read16(base) != sig0) break;   /* wrapped onto anchor -> alias */
    }
    return i * CACHE_STEP_KB;                          /* contiguous KB from base_kb */
}

/*--- target memory seam: the CPU-dispatched >1 MB mover ---------------------*/
#if defined(__WATCOMC__)
#include "dma.h"   /* xmem_read16 / xmem_write16 */
unsigned int cache_mem_read16(unsigned long phys)
{
    return (unsigned int) xmem_read16((uint32_t) phys);
}
void cache_mem_write16(unsigned long phys, unsigned int val)
{
    xmem_write16((uint32_t) phys, (uint16_t) val);
}
#endif
