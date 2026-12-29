/*============================================================================
 * test_dma_nc.c - host goldens for the XDMABUF reserve hardening (dma_nc.c).
 *
 * Piece 1 (dma_mark_noncacheable): SCAMP detect (mirrors c12_probe) + program
 *   the 0x0D/0x0E NC window, against the built-in 0xEC/0xED register sim.
 * Piece 2 (dma_span_is_dram / dma_readback_ok): the write/read-back DRAM
 *   confirmation, driven through self-contained xmem stubs that model a DRAM
 *   window with an optional open-bus (dark) region -- so BOTH the round-trip
 *   (DRAM) and the mismatch (hole) verdicts are exercised here, not just on iron.
 *
 * Build: cc -std=c89 -DDMA_NIC -o t dma_nc.c test_dma_nc.c
 *============================================================================*/
#include <stdio.h>
#include "dma.h"

static int g_pass = 0, g_fail = 0;
static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

/*--- self-contained xmem stubs: a DRAM window [g_base, g_base+8192) with an
 * open-bus tail from g_dark offset (writes swallowed, reads 0xFFFF). ----------*/
#define MEMWORDS 4096
static unsigned short g_mem[MEMWORDS];
static unsigned long  g_base;
static unsigned long  g_dark;                 /* byte offset at/after which is dark */
static void mem_reset(unsigned long base, unsigned long dark)
{
    int i; g_base = base; g_dark = dark;
    for (i = 0; i < MEMWORDS; i++) g_mem[i] = 0;
}
uint16_t xmem_read16(uint32_t phys)
{
    unsigned long off = (unsigned long) phys - g_base;
    if (off >= (unsigned long) MEMWORDS * 2UL || off >= g_dark) return (uint16_t) 0xFFFF;
    return g_mem[off >> 1];
}
void xmem_write16(uint32_t phys, uint16_t value)
{
    unsigned long off = (unsigned long) phys - g_base;
    if (off >= (unsigned long) MEMWORDS * 2UL || off >= g_dark) return;  /* open bus */
    g_mem[off >> 1] = value;
}

int main(void)
{
    printf("=== XDMABUF reserve hardening (dma_nc, host) ===\n\n");

    /* ---- Piece 1: SCAT/Forex non-cacheable programmer (protects SCAMP 0x0E!) ---- */
    printf("[dma_mark_noncacheable: SCAT 0x1C & Forex 0x15 NC boundary]\n");
    dma_nc_sim_reset();
    check("no chipset -> not marked (0)",        dma_mark_noncacheable(8192UL, 256UL) == 0);
    dma_nc_sim_scamp(0xD0);
    check("SCAMP -> NOT marked (protects ABAXS 0x0E)", dma_mark_noncacheable(8192UL, 256UL) == 0);
    dma_nc_sim_scat();
    check("SCAT -> marked (1)",                   dma_mark_noncacheable(8192UL, 256UL) == 1);
    check("  SCAT boundary reg 0x1C = 8192/64 = 128", dma_nc_sim_reg(0x1C) == 128);
    check("SCAT unaligned base rounds down to 64K",
          dma_mark_noncacheable(8200UL, 128UL) == 1 && dma_nc_sim_reg(0x1C) == 128);
    check("size 0 -> 0",                          dma_mark_noncacheable(8192UL, 0UL) == 0);
    check("base 0xFF (16320 KB, disabled sentinel) -> 0", dma_mark_noncacheable(255UL * 64UL, 64UL) == 0);
    check("base > 16 MB range -> 0",              dma_mark_noncacheable(256UL * 64UL, 64UL) == 0);
    dma_nc_sim_forex();
    check("Forex -> marked (1)",                  dma_mark_noncacheable(15360UL, 128UL) == 1);
    check("  Forex boundary reg 0x15 = 15 MB",    dma_nc_sim_reg(0x15) == 15);
    check("Forex at 16320 KB (0x0F MB, valid N5)", dma_mark_noncacheable(16320UL, 64UL) == 1 && dma_nc_sim_reg(0x15) == 15);
    check("Forex at 255 MB (0xFF sentinel) -> 0", dma_mark_noncacheable(255UL * 1024UL, 64UL) == 0);

    /* ---- Piece 2: span DRAM confirmation ---- */
    printf("\n[dma_readback_ok: pure decision]\n");
    {
        unsigned int w[3]  = { 0x55AA, 0xAA55, 0x1234 };
        unsigned int ok[3] = { 0x55AA, 0xAA55, 0x1234 };
        unsigned int no[3] = { 0x55AA, 0xAA55, 0xFFFF };
        check("all match -> 1",                   dma_readback_ok(w, ok, 3) == 1);
        check("one mismatch -> 0",                dma_readback_ok(w, no, 3) == 0);
    }

    printf("\n[dma_span_is_dram: write/read-back over xmem]\n");
    mem_reset(0x00F00000UL, 0xFFFFFFFFUL);         /* 15 MB base, all DRAM */
    check("all-DRAM span -> 1",                   dma_span_is_dram(0x00F00000UL, 64UL) == 1);
    mem_reset(0x00F00000UL, 0UL);                  /* entire window open bus */
    check("open-bus span -> 0",                   dma_span_is_dram(0x00F00000UL, 64UL) == 0);
    mem_reset(0x00F00000UL, 40UL);                 /* dark from offset 40 (last probe @62) */
    check("DRAM with a dark tail -> 0",           dma_span_is_dram(0x00F00000UL, 64UL) == 0);
    mem_reset(0x00F00000UL, 0xFFFFFFFFUL);
    check("too-small span (<6 B) -> 1 (skip)",    dma_span_is_dram(0x00F00000UL, 4UL) == 1);

    printf("\n--------------------------------------------\n");
    printf("dma_nc host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
