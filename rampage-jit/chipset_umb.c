/*============================================================================
 * chipset_umb.c - INIT-time chipset shadow-RAM UMB provisioning (reclaimable)
 *
 * The routine the low stub far-calls at INIT, BEFORE uma_find (task #126,
 * default-on per the 2026-07-02 policy): detect the motherboard chipset and, if
 * it can present UMBs by shadow RAM (shadow_regions > 0 -- SCAT/NEAT), shadow-
 * ENABLE every empty UMA block as R/W RAM, so the stub's uma_find then finds and
 * claims a larger writable run and hands it to the engine (boot_umb_seg/para).
 *
 * This is the real-mode motherboard-backfill technique QEMM/386MAX use, the third
 * UMB path alongside board-backed UMA (#73) and passive uma_find. It calls
 * ck286_detect() + ops->shadow_set() DIRECTLY -- no mm_provider registry -- because
 * the blob's BSS is not zeroed (a registry counter would be garbage); the ck286
 * ops tables are const and need no init. The mm_arbitrate() policy (chipset serves
 * UMBs, a bank-switch board keeps EMS) is applied via the exclude range the stub
 * passes: a live board frame is reserved so we never shadow over a bank-switch card.
 *
 * Safety: uma_scan classifies first, so a block holding a live option/system ROM
 * or video is never a candidate (the 82C836 datasheet's bus-contention lockup is
 * avoided); and uma_find independently write/read-back VERIFIES before claiming,
 * so a block with no backing DRAM is silently dropped. INIT-only: pure I/O +
 * memory pokes, no mover, no manager state -- safe during CONFIG.SYS device init.
 *============================================================================*/

#include "umamap.h"
#include "ck_hal.h"

#define UMA_C0000_SEG   0xC000u    /* shadow region 0 == C0000 (ck286 convention) */
#define UMA_BLK_PARA    0x400u     /* 16 KB in paragraphs                          */

/* excl_seg/excl_para reserve a live board frame (0/0 = none). Returns the number
 * of 16 KB blocks shadow-enabled (0 => no UMB-capable chipset, nothing changed). */
unsigned int chipset_umb_provision(unsigned int excl_seg, unsigned int excl_para)
{
    const chipset_ops_t *cs;
    uma_map_t     map;
    unsigned int  cand[UMA_BLOCKS];
    unsigned int  excl[UMA_BLOCKS];
    int           nexcl = 0, ncand, i;
    unsigned int  done = 0;

    cs = ck286_detect();
    if (cs == 0 || cs->shadow_regions == 0) return 0;   /* no shadow-UMB chipset */

    /* Expand the reserved frame into its 16 KB block segments. */
    {
        unsigned int s = excl_seg, p = excl_para;
        for (; p >= UMA_BLK_PARA && nexcl < UMA_BLOCKS; s += UMA_BLK_PARA, p -= UMA_BLK_PARA)
            excl[nexcl++] = s;
    }

    uma_scan(&map, excl, nexcl);                        /* classify: skip ROM/video/excl */
    ncand = uma_umb_candidates(&map, cand, UMA_BLOCKS);

    for (i = 0; i < ncand; i++) {
        unsigned int seg = cand[i];
        int region;
        if (seg < UMA_C0000_SEG) continue;              /* A/B video: not a shadow region */
        region = (int)((seg - UMA_C0000_SEG) / UMA_BLK_PARA);
        if (region >= (int)cs->shadow_regions) continue;
        if (cs->shadow_set(region, SHADOW_RW) == HAL_OK) done++;
    }
    return done;
}
