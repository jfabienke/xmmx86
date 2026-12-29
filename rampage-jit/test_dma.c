/*============================================================================
 * test_dma.c - host test: XDMABUF DMA-safe allocator
 *
 * Verifies the guarantees an ISA bus-master NIC needs: alignment, the
 * boundary-no-cross rule, the min_phys/max_phys window, physical contiguity
 * (non-overlap), free/coalesce/reuse, and pool exhaustion.
 *
 * Build: cc -std=c89 -o t dma_alloc.c test_dma.c
 *============================================================================*/

#include <stdio.h>
#include "dma.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

static dma_constraints_t cons(unsigned long minp, unsigned long maxp, unsigned int len,
                              unsigned int align, unsigned long bnd, unsigned int pool)
{
    dma_constraints_t c;
    c.min_phys  = minp;
    c.max_phys  = maxp;
    c.len       = (unsigned short) len;
    c.alignment = (unsigned short) align;
    c.boundary  = bnd;
    c.flags     = DMA_F_BUS_MASTER | DMA_F_WRITE;
    c.pool      = (unsigned short) pool;
    return c;
}

int main(void)
{
    dma_constraints_t c;
    dma_xmem_buf_t a, b, t;
    int r;

    printf("=== XDMABUF DMA allocator (host) ===\n\n");

    dma_pool_init(0x100000UL, 0x100000UL);     /* 1 MB pool at the 1 MB line */
    check("fresh pool_free == 0x100000",        dma_pool_free() == 0x100000UL);

    printf("[allocation + constraints]\n");
    c = cons(0, DMA_ISA_MAX_PHYS, 1600, 16, 0, DMA_POOL_XDMABUF);
    r = dma_alloc(&c, &a);
    check("alloc 1600-byte RX buffer ok",       r == 0);
    check("  phys 16-byte aligned",             (a.phys & 15UL) == 0);
    check("  phys >= pool base",                a.phys >= 0x100000UL);
    check("  phys+len within pool",             a.phys + a.len <= 0x200000UL);
    check("  phys < 16 MB (ISA visible)",       a.phys < DMA_ISA_MAX_PHYS);
    check("  len/handle/pool recorded",         a.len == 1600 && a.handle != 0 && a.pool == DMA_POOL_XDMABUF);

    c = cons(0, DMA_ISA_MAX_PHYS, 512, 256, 0, DMA_POOL_XDMABUF);
    r = dma_alloc(&c, &b);
    check("alloc 256-byte aligned ok",          r == 0 && (b.phys & 255UL) == 0);
    check("  no overlap with first buffer",     b.phys >= a.phys + a.len);

    printf("\n[free / coalesce / reuse]\n");
    {
        unsigned long before = dma_pool_free();
        dma_free(&b);
        check("free returns its bytes",         dma_pool_free() == before + 512UL);
        dma_free(&a);
        check("all freed -> full pool",         dma_pool_free() == 0x100000UL);
        c = cons(0, DMA_ISA_MAX_PHYS, 1600, 16, 0, DMA_POOL_XDMABUF);
        r = dma_alloc(&c, &t);
        check("re-alloc reuses the base",       r == 0 && t.phys == 0x100000UL);
        dma_free(&t);
    }

    printf("\n[boundary must not be crossed]\n");
    dma_pool_init(0x100000UL, 0x100000UL);
    c = cons(0, DMA_ISA_MAX_PHYS, 0xFF00, 16, 0, DMA_POOL_XDMABUF);
    dma_alloc(&c, &a);                          /* fills 0x100000..0x10FF00 */
    c = cons(0, DMA_ISA_MAX_PHYS, 0x200, 16, 0x10000, DMA_POOL_XDMABUF);
    r = dma_alloc(&c, &b);
    check("boundary-constrained alloc ok",      r == 0);
    check("  bumped to 64 KB boundary (0x110000)", b.phys == 0x110000UL);
    check("  does not cross the boundary",       (b.phys / 0x10000UL) == ((b.phys + b.len - 1) / 0x10000UL));

    printf("\n[address window]\n");
    dma_pool_init(0x100000UL, 0x100000UL);
    c = cons(0, 0x100400UL, 0x800, 16, 0, DMA_POOL_XDMABUF);
    check("max_phys too low -> -1",             dma_alloc(&c, &a) == -1);

    dma_pool_init(0x100000UL, 0x100000UL);
    c = cons(0x180000UL, DMA_ISA_MAX_PHYS, 0x100, 16, 0, DMA_POOL_XDMABUF);
    r = dma_alloc(&c, &a);
    check("min_phys honored",                   r == 0 && a.phys >= 0x180000UL);

    printf("\n[overflow & boundary safety]\n");
    dma_pool_init(0x100000UL, 0x100000UL);
    c = cons(0xFFFFF800UL, DMA_ISA_MAX_PHYS, 0x1000, 16, 0, DMA_POOL_XDMABUF);
    check("32-bit min_phys+len wraparound -> -1", dma_alloc(&c, &a) == -1);
    c = cons(0, DMA_ISA_MAX_PHYS, 0x2000, 16, 0x1000, DMA_POOL_XDMABUF);
    check("len > boundary rejected -> -1",          dma_alloc(&c, &a) == -1);

    printf("\n[exhaustion]\n");
    dma_pool_init(0x100000UL, 4096UL);
    c = cons(0, DMA_ISA_MAX_PHYS, 4096, 16, 0, DMA_POOL_XDMABUF);
    check("alloc fills the pool",               dma_alloc(&c, &a) == 0);
    c = cons(0, DMA_ISA_MAX_PHYS, 16, 16, 0, DMA_POOL_XDMABUF);
    check("further alloc -> -1",                dma_alloc(&c, &b) == -1);

    printf("\n--------------------------------------------\n");
    printf("XDMABUF host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
