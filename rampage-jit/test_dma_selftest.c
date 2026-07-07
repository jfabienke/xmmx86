/*============================================================================
 * test_dma_selftest.c - the DMA fast-path gate (host, over the g_xfer model)
 *
 * Drives dma_selftest through its MM/CPU-side gates: a healthy reserved pool
 * with A20 up passes; no pool, A20 down, and a too-small pool each fail with the
 * right DMA_ST_* code. xms_a20_query is stubbed here so both A20 states can be
 * driven without linking the A20 manager.
 *
 * Build: cc -std=c89 -o t gxfer.c xmem.c dma_alloc.c dma_selftest.c test_dma_selftest.c
 *============================================================================*/

#include <stdio.h>
#include "dma.h"
#include "gxfer.h"

/*--- stub the A20 manager so the test can drive both states ---*/
static int g_a20 = 1;
int xms_a20_query(void) { return g_a20; }

static int g_pass, g_fail;
static void chk(const char *w, int c)
{
    printf("  [%s] %s\n", c ? "PASS" : "FAIL", w);
    if (c) g_pass++; else g_fail++;
}

#define POOL_BASE 0x100000UL     /* 1 MB line, inside the 1.5 MB g_xfer model */
#define POOL_SIZE 0x40000UL      /* 256 KB */

int main(void)
{
    printf("dma_selftest - DMA fast-path gate (host)\n");
    printf("----------------------------------------\n");
    g_xfer_init(0);

    /* healthy: pool reserved + A20 up -> OK */
    printf("[healthy: pool + A20]\n");
    g_a20 = 1;
    dma_pool_init(POOL_BASE, POOL_SIZE);
    chk("selftest -> DMA_ST_OK", dma_selftest() == DMA_ST_OK);

    /* no pool reserved -> NO_POOL */
    printf("\n[no pool reserved]\n");
    dma_pool_init(0UL, 0UL);
    chk("selftest -> DMA_ST_NO_POOL", dma_selftest() == DMA_ST_NO_POOL);

    /* A20 held low -> A20 (LOADALL to >1 MB would wrap) */
    printf("\n[A20 disabled]\n");
    dma_pool_init(POOL_BASE, POOL_SIZE);
    g_a20 = 0;
    chk("selftest -> DMA_ST_A20", dma_selftest() == DMA_ST_A20);
    g_a20 = 1;

    /* pool too small for the round-trip's two 64B buffers -> ROUNDTRIP */
    printf("\n[pool too small to allocate]\n");
    dma_pool_init(POOL_BASE, 32UL);      /* < one 64B buffer */
    chk("selftest -> DMA_ST_ROUNDTRIP", dma_selftest() == DMA_ST_ROUNDTRIP);

    printf("----------------------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
