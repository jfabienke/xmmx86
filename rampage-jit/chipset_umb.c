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
#ifdef PCI_CHIP
#include "ck_pci.h"
#endif

#define UMA_C0000_SEG   0xC000u    /* shadow region 0 == C0000 (ck286 convention) */
#define UMA_BLK_PARA    0x400u     /* 16 KB in paragraphs                          */

extern unsigned int ck_shadow_reclaimed_kb(void);
extern void         ck_shadow_reset_reclaimed(void);

/* User /EXCLUDE= / /ADAPTER* ranges passed by chip_head.asm (max 4 pairs).
 * Lives in _DATA (initialized non-zero sentinel? chip_head.asm calls
 * chipset_umb_clear_excl() unconditionally before populating). */
#define CHIP_MAX_USER_EXCL 4
static struct { unsigned int lo, hi; } g_user_excl[CHIP_MAX_USER_EXCL];
static int g_user_excl_n = 0;

void chipset_umb_clear_excl(void) { g_user_excl_n = 0; }
void chipset_umb_add_excl(unsigned int lo, unsigned int hi)
{
    if (g_user_excl_n < CHIP_MAX_USER_EXCL && lo < hi) {
        g_user_excl[g_user_excl_n].lo = lo;
        g_user_excl[g_user_excl_n].hi = hi;
        g_user_excl_n++;
    }
}

unsigned int chipset_umb_reclaimed_kb(void)
{
    return ck_shadow_reclaimed_kb();
}

/* Expand an arbitrary [lo, hi) paragraph range into every 16 KB UMA block it
 * overlaps (even partial/unaligned ranges < 16 KB). */
static void add_excl_range(unsigned int *excl, int *nexcl,
                           unsigned int lo, unsigned int hi)
{
    unsigned long s, e;
    if (lo >= hi) return;
    s = (unsigned long)lo & ~((unsigned long)UMA_BLK_PARA - 1UL);
    e = ((unsigned long)hi + (UMA_BLK_PARA - 1UL)) & ~((unsigned long)UMA_BLK_PARA - 1UL);
    for (; s < e && s < 0x10000UL && *nexcl < UMA_BLOCKS; s += UMA_BLK_PARA) {
        if (s >= UMA_FIRST_SEG) excl[(*nexcl)++] = (unsigned int)s;
    }
}

/* Return whether ALL 16 KB blocks sharing the hardware shadow-enable bit with
 * `region` are UMA_EMPTY. Prevents coarse-granular chipsets (32/64/128/192 KB)
 * from mapping uninitialized DRAM over a live VGA/option/system ROM sibling! */
static int group_all_empty(const chipset_ops_t *cs, const uma_map_t *map, int region)
{
    int first = region, count = 1, r;

#ifdef PCI_CHIP
    if (cs == &ops_pci) {
        count = pci_region_granularity(region, &first);
    } else
#endif
    if (cs == &ops_sis_85c310) {
        /* c17: C000-CFFF = 64 KB (regions 0..3); D000-DFFF enables C+D = 128 KB (0..7) */
        first = 0;
        count = (region >= 4) ? 8 : 4;
    } else if (cs == &ops_vlsi_vl82c20x || cs == &ops_ct_neat) {
        /* 64 KB granularity */
        first = region & ~3;
        count = 4;
    } else if (cs == &ops_ct_scat || cs == &ops_sis_85c401 || cs == &ops_forex_frx36c300) {
        /* 32 KB ROMCS / WP granularity */
        first = region & ~1;
        count = 2;
    }

    for (r = first; r < first + count; r++) {
        unsigned int seg = UMA_C0000_SEG + (unsigned int)r * UMA_BLK_PARA;
        int idx = (int)((seg - UMA_FIRST_SEG) / UMA_BLK_PARA);
        if (idx < 0 || idx >= UMA_BLOCKS) return 0;
        if (map->cls[idx] != UMA_EMPTY)   return 0;
    }
    return 1;
}

#ifdef DMA_GATE
#include "dma_probe.h"
#if defined(__WATCOMC__)
#include <i86.h>
/* 128-byte buffer guarantees a 48-byte aligned slice that NEVER straddles a
 * 64 KB physical boundary (required by the 8237 16-bit address counter). */
static unsigned char dma_scratch[128];
#endif
static void umb_dma_gate_init(void)
{
#if defined(__WATCOMC__)
    unsigned char far *p = (unsigned char far *)dma_scratch;
    unsigned long base = ((unsigned long)FP_SEG(p) << 4) + FP_OFF(p);
    if ((base & 0xFFFFUL) > (0x10000UL - 48UL)) base += 64UL;
    dma_probe_init(base, base + 32UL);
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

    ck_shadow_reset_reclaimed();
    cs = ck286_detect();
    if (cs == 0 || cs->shadow_regions == 0) return 0;   /* no shadow-UMB chipset */

    /* Expand the reserved board frame AND all user /EXCLUDE= ranges. */
    if (excl_para > 0 && (unsigned long)excl_seg + excl_para <= 0x10000UL)
        add_excl_range(excl, &nexcl, excl_seg, (unsigned int)(excl_seg + excl_para));
    for (i = 0; i < g_user_excl_n; i++)
        add_excl_range(excl, &nexcl, g_user_excl[i].lo, g_user_excl[i].hi);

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
        if (!group_all_empty(cs, &map, region)) continue; /* never shadow over live ROM sibling! */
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
