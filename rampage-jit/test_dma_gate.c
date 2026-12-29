/*============================================================================
 * test_dma_gate.c - DMA-reachability gate wired into chipset_umb_provision
 *
 * Compiled with -DDMA_GATE, this drives the real provision path (ck286 detect ->
 * uma classify -> shadow_set) with the 8237 host sim underneath, and proves the
 * gate's end-to-end effect: a DMA-dark shadowed block is REVERTED (shadow off)
 * so uma_find later drops it, its neighbours survive, and when the DMA test is
 * untrusted the gate fails OPEN (nothing excluded). Mirrors the SCAT scenario in
 * test_chipset_umb.c so the only variable is DMA reachability.
 *============================================================================*/

#include <stdio.h>
#include "umamap.h"
#include "ck_hal.h"
#include "dma_probe.h"

extern unsigned int chipset_umb_provision(unsigned int excl_seg, unsigned int excl_para);

static int g_pass, g_fail;
static void chk(const char *w, int c)
{
    printf("  [%s] %s\n", c ? "PASS" : "FAIL", w);
    if (c) g_pass++; else g_fail++;
}

/* a fresh SCAT machine: C000 option ROM, F000 BIOS, rest empty */
static void scat_machine(void)
{
    umasim_reset();
    umasim_set_rom(0xC000, 16);
    umasim_set_rom(0xF000, 64);
    cksim_reset();
    cksim_set_reg(0x40, 0x01);
    cksim_set_reg(0x48, 0xC0);
    cksim_set_reg(0x4D, 0x06);             /* DRAM cfg nibble >= 4: shadow R/W-capable */
}

int main(void)
{
    unsigned int base_n, n;

    printf("dma_gate - DMA-reachability wired into chipset_umb_provision\n");
    printf("----------------------------------------------------------\n");

    /* --- baseline: DMA healthy -> identical to the ungated path --- */
    printf("[healthy 8237: gate active, nothing DMA-dark]\n");
    scat_machine();
    dma_sim_reset();                              /* mem2mem on, no dark window */
    base_n = chipset_umb_provision(0, 0);
    chk("provisioned > 0 blocks", base_n > 0);
    chk("D000 shadow-enabled (0x4B bit4 set)", (cksim_get_reg(0x4B) & 0x10) != 0);

    /* --- D000 is DMA-dark: shadowed by the CPU but DMA can't reach it --- */
    printf("\n[D000 DMA-dark: must be reverted + excluded]\n");
    scat_machine();
    dma_sim_reset();
    dma_sim_set_unreachable(0xD000, 0xD400);      /* D0000-D3FFF unreachable */
    n = chipset_umb_provision(0, 0);
    chk("D000 shadow REVERTED (0x4B bit4 clear)", (cksim_get_reg(0x4B) & 0x10) == 0);
    /* C400 shares SCAT's 32 KB ROMCS bit with the C000 option ROM so it is
     * safely skipped; C800 (region 2, bit2) is the independent empty neighbour. */
    chk("C400 ROM sibling safely NOT shadowed (0x4B bit1 clear)", (cksim_get_reg(0x4B) & 0x02) == 0);
    chk("C800 neighbour kept (0x4B bit2 set)",   (cksim_get_reg(0x4B) & 0x04) != 0);
    chk("count is exactly one less", n == base_n - 1);

    /* --- no trusted DMA test (no mem-to-mem): gate fails OPEN, D000 kept --- */
    printf("\n[untrusted 8237: gate fail-open, dark block kept]\n");
    scat_machine();
    dma_sim_reset();
    dma_sim_set_mem2mem(0);                        /* positive control will fail */
    dma_sim_set_unreachable(0xD000, 0xD400);      /* would exclude D000 if gate active */
    n = chipset_umb_provision(0, 0);
    chk("fail-open: D000 kept (0x4B bit4 set)", (cksim_get_reg(0x4B) & 0x10) != 0);
    chk("fail-open: full count restored", n == base_n);

    /* --- D000 shadow is aliased / partial-decode: full-16K verify rejects it --- */
    printf("\n[D000 aliased shadow: full-fill verify rejects it]\n");
    scat_machine();
    dma_sim_reset();                              /* DMA is fine here */
    umasim_set_verify_fail(0xD000);               /* but the 16K verify fails */
    n = chipset_umb_provision(0, 0);
    chk("D000 verify-failed -> shadow REVERTED (bit4 clear)", (cksim_get_reg(0x4B) & 0x10) == 0);
    chk("C800 neighbour kept (bit2 set)",         (cksim_get_reg(0x4B) & 0x04) != 0);
    chk("count one less (aliased block dropped)", n == base_n - 1);

    printf("----------------------------------------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
