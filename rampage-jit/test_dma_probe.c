/*============================================================================
 * test_dma_probe.c - DMA-reachability probe logic (host, via the 8237 sim)
 *
 * Exercises the accept/reject + self-calibration behaviour: a reachable block
 * passes, a DMA-dark block is rejected, and a machine without mem-to-mem (or a
 * dead control) disables the gate so it fails OPEN (returns reachable for all).
 *============================================================================*/

#include <stdio.h>
#include "dma_probe.h"

#define SRC_PHYS  0x08000UL     /* conventional scratch: DMA source          */
#define CTL_PHYS  0x08100UL     /* conventional scratch: positive control    */

static int g_pass, g_fail;
static void chk(const char *w, int c)
{
    printf("  [%s] %s\n", c ? "PASS" : "FAIL", w);
    if (c) g_pass++; else g_fail++;
}

int main(void)
{
    printf("dma_probe - INIT DMA-reachability gate\n");
    printf("-------------------------------------\n");

    /* --- positive control: mem-to-mem works -> gate ACTIVE --- */
    printf("[calibration: healthy machine]\n");
    dma_sim_reset();
    dma_probe_init(SRC_PHYS, CTL_PHYS);
    chk("calibrate() -> gate active (control reachable)", dma_probe_calibrate() == 1);
    chk("D000 block reachable", dma_block_reachable(0xD000) == 1);
    chk("C000 block reachable", dma_block_reachable(0xC000) == 1);

    /* --- a DMA-dark 16K window (shadow the CPU can write but DMA can't) --- */
    printf("\n[D000-D3FF is DMA-dark]\n");
    dma_sim_reset();
    dma_sim_set_unreachable(0xD000, 0xD400);   /* D0000-D3FFF unreachable */
    dma_probe_init(SRC_PHYS, CTL_PHYS);
    chk("calibrate() still active (control is elsewhere)", dma_probe_calibrate() == 1);
    chk("D000 REJECTED (DMA cannot reach)", dma_block_reachable(0xD000) == 0);
    chk("D400 reachable (just past the dark window)", dma_block_reachable(0xD400) == 1);
    chk("C000 reachable", dma_block_reachable(0xC000) == 1);

    /* --- machine without 8237 mem-to-mem -> gate FAIL-OPEN --- */
    printf("\n[no mem-to-mem support]\n");
    dma_sim_reset();
    dma_sim_set_mem2mem(0);
    dma_probe_init(SRC_PHYS, CTL_PHYS);
    chk("calibrate() -> gate DISABLED", dma_probe_calibrate() == 0);
    chk("fail-open: D000 returns reachable", dma_block_reachable(0xD000) == 1);
    chk("fail-open: even a dark block returns reachable",
        (dma_sim_set_unreachable(0xD000, 0xD400), dma_block_reachable(0xD000) == 1));

    /* --- dead control buffer (unreachable) also disables the gate --- */
    printf("\n[positive control itself unreachable]\n");
    dma_sim_reset();
    dma_sim_set_unreachable(0x0800, 0x0900);   /* covers CTL_PHYS 0x08100 */
    dma_probe_init(SRC_PHYS, CTL_PHYS);
    chk("calibrate() -> gate DISABLED (control failed)", dma_probe_calibrate() == 0);
    chk("fail-open: D000 returns reachable", dma_block_reachable(0xD000) == 1);

    /* --- auto-calibrate on first reachable() call --- */
    printf("\n[auto-calibrate]\n");
    dma_sim_reset();
    dma_probe_init(SRC_PHYS, CTL_PHYS);
    chk("reachable() before explicit calibrate -> 1", dma_block_reachable(0xC000) == 1);

    printf("-------------------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
