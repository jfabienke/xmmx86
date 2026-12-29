/*============================================================================
 * dma_selftest.c - DMA fast-path gate (the MM/CPU-side half)
 *
 * Proves, at runtime, that the XDMABUF substrate is safe to build a NIC fast
 * path on -- BEFORE any bus-master descriptor is programmed. It exercises what
 * the memory manager can actually prove on its own:
 *
 *   #1 a pool was reserved out-of-band (dma_pool_init ran)           -> DMA_ST_NO_POOL
 *   #2 A20 is held enabled (CPU LOADALL to >1 MB wraps without it)   -> DMA_ST_A20
 *   #3 the LOADALL mover round-trips two distinct pool buffers       -> DMA_ST_ROUNDTRIP
 *      (write two signatures, read both back -> reach + distinct addressing)
 *   #4 alignment + boundary constraints are honored by dma_alloc     -> DMA_ST_CONSTRAINT
 *
 * NOT covered here (honest boundary): whether a SPECIFIC NIC's bus master can
 * reach the pool (the doc's gate #4) needs the device on the bus and is the NIC
 * driver's own probe -- the sibling of the 8237 dma_probe used for UMBs; both are
 * real-hardware-gated (86Box has no true ISA bus-master NIC model, and models DMA
 * device-driven anyway). The bounded-window gate (#7) is structural: the xmem_*
 * primitives are CLI'd and <= 64 KB by construction, not a runtime variable.
 *
 * Uses only the frozen dma.h ABI + xms_a20_query (fn 07h). Host-testable: the
 * pool round-trip rides the g_xfer model memory.
 *============================================================================*/

#include "dma.h"
#include "gxfer.h"

extern int xms_a20_query(void);        /* XMS fn 07h: 1 = A20 enabled */

int dma_selftest(void)
{
    dma_constraints_t c;
    dma_xmem_buf_t    a, b;

    /* #1 pool present */
    if (dma_pool_free() == 0UL) return DMA_ST_NO_POOL;

    /* #2 A20 held (the fast path requires a global enable while DMA is live) */
    if (!xms_a20_query()) return DMA_ST_A20;

    /* #3 LOADALL/unreal round-trip: prove g_fast on buffer `a` if a NIC calls
     *    dma_selftest() before any client has issued XMS Fn 0Bh (Move). */
    c.min_phys  = 0UL;
    c.max_phys  = DMA_ISA_MAX_PHYS;
    c.len       = 64;
    c.alignment = 16;
    c.boundary  = 0UL;
    c.flags     = (unsigned int)(DMA_F_BUS_MASTER | DMA_F_CONTIGUOUS);
    c.pool      = DMA_POOL_XDMABUF;
    if (dma_alloc(&c, &a) != 0) return DMA_ST_ROUNDTRIP;
    if (dma_alloc(&c, &b) != 0) { dma_free(&a); return DMA_ST_ROUNDTRIP; }
#if defined(__WATCOMC__)
    if (!g_xfer_fast()) (void) g_xfer_self_test((uint32_t) a.phys);
#endif
    xmem_write16(a.phys, 0xA5A5u);
    xmem_write16(b.phys, 0x5A5Au);
    if (xmem_read16(a.phys) != 0xA5A5u || xmem_read16(b.phys) != 0x5A5Au) {
        dma_free(&a); dma_free(&b);
        return DMA_ST_ROUNDTRIP;
    }
    dma_free(&a);
    dma_free(&b);

    /* #4 constraint placement: 256-byte aligned, must not cross a 64 KB boundary */
    c.len       = 0x200;
    c.alignment = 256;
    c.boundary  = 0x10000UL;
    if (dma_alloc(&c, &a) != 0) return DMA_ST_CONSTRAINT;
    if ((a.phys & 0xFFUL) != 0UL ||
        (a.phys / 0x10000UL) != ((a.phys + (unsigned long)a.len - 1UL) / 0x10000UL)) {
        dma_free(&a);
        return DMA_ST_CONSTRAINT;
    }
    dma_free(&a);

    return DMA_ST_OK;
}
