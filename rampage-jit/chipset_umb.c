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

#ifdef DMA_GATE
/* Opt-in (DMAGATE=1): before offering a shadowed block as a UMB, prove an 8237
 * DMA cycle can reach it -- a block the CPU can write but DMA cannot is unsafe
 * for disk/floppy/NIC buffers. Self-calibrating + fail-open: if the DMA test is
 * untrusted on this machine (e.g. an emulator without an autonomous 8237, or a
 * chipset without mem-to-mem) the gate disables itself and nothing is excluded.
 * See dma_probe.c. */
#include "dma_probe.h"
#if defined(__WATCOMC__)
#include <i86.h>
static unsigned char dma_scratch[64];   /* [0..15]=DMA source, [32..47]=control */
#endif
static void umb_dma_gate_init(void)
{
#if defined(__WATCOMC__)
    unsigned char far *p = (unsigned char far *)dma_scratch;
    unsigned long base = ((unsigned long)FP_SEG(p) << 4) + FP_OFF(p);
    dma_probe_init(base, base + 32);
#else
    dma_probe_init(0x8000UL, 0x8100UL);    /* host sim: fixed conventional scratch */
#endif
    dma_probe_calibrate();
}
#endif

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

#ifdef DMA_GATE
    umb_dma_gate_init();                                 /* positive control on conv. RAM */
#endif

    for (i = 0; i < ncand; i++) {
        unsigned int seg = cand[i];
        int region;
        if (seg < UMA_C0000_SEG) continue;              /* A/B video: not a shadow region */
        region = (int)((seg - UMA_C0000_SEG) / UMA_BLK_PARA);
        if (region >= (int)cs->shadow_regions) continue;
        if (cs->shadow_set(region, SHADOW_RW) != HAL_OK) continue;
#ifdef DMA_GATE
        if (!uma_verify_block(seg) ||                    /* aliased/partial-decode shadow */
            !dma_block_reachable(seg)) {                 /* or CPU-writable but DMA-dark  */
            cs->shadow_set(region, SHADOW_DISABLED);     /* revert so uma_find drops it   */
            continue;
        }
#endif
        done++;
    }
    return done;
}

/* Driver-INIT-time DMA-buffer coherency helper via the FULL chipset_ops path
 * (any nc_count>0 chipset, no duplication). NOTE: the XDMABUF auto-reserve does
 * NOT call this -- it runs lazily at the first XMS call, after this INIT-only
 * CHIP blob is reclaimed, so the auto-path uses the small resident SCAMP-specific
 * dma_mark_noncacheable() in dma_nc.c instead. This remains the general entry for
 * any driver-INIT-time caller (0 resident bytes; host-tested). See dma_nc.c.
 *
 * If the detected motherboard chipset can mark memory non-cacheable (nc_count > 0
 * -- e.g. VLSI
 * SCAMP), mark [base_kb, base_kb+size_kb) non-cacheable so a cached late-286/386
 * keeps a bus-master DMA buffer (the XDMABUF reserve) coherent. base_kb may exceed
 * 1 MB -- the reason this is KB-addressed and lives here (registry-free, direct
 * ck286_detect + nc_write, the same INIT discipline as chipset_umb_provision --
 * the blob BSS is not zeroed) rather than behind the seg-bounded mm_region_t path,
 * whose 16-bit segment tops out below 1 MB. Returns 1 if marked, 0 if the chipset
 * has no NC control (best-effort: no marking is needed on a machine with no cache,
 * or a cache that snoops DMA and self-invalidates; a NON-snooping cache -- write-
 * back most acutely, but non-snooping write-through has the same RX read-staleness
 * -- wants it. A chipset that can't express NC is never fatal to the reserve). */
unsigned int chipset_umb_dma_noncacheable(unsigned long base_kb, unsigned long size_kb)
{
    const chipset_ops_t *cs = ck286_detect();
    if (cs == 0 || cs->nc_count == 0) return 0;
    return (cs->nc_write(0, base_kb, size_kb) == HAL_OK) ? 1u : 0u;
}
