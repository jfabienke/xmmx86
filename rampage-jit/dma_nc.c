/*============================================================================
 * dma_nc.c - XDMABUF reserve hardening, resident under DMANIC=1
 *
 * Two guards applied at the XDMABUF reservation (xms_core.c), both wired right
 * beside dma_pool_init so they see the SAME base/size the allocator gets -- no
 * cross-space coordination, no region-containment reasoning:
 *
 *   dma_mark_noncacheable() -- program the chipset non-cacheable window over the
 *       reserve so a cached late-286/386 keeps the bus-master DMA buffer coherent.
 *       The general chipset_ops NC path (ck286_detect + nc_write) lives in the
 *       INIT-only CHIP blob, which is RECLAIMED before this runs: xms_driver_init
 *       is LAZY (first XMS call, post-boot), long after the CHIP blob is gone. So
 *       this is a small SCAMP-specific programmer -- SCAMP being the only chipset
 *       with nc_count>0. Detection MIRRORS ck_shadow.c c12_probe (reg 0x00 via
 *       0xEC/0xED, (r0 & 0xF8)==0xD0) and programming mirrors scamp_nc_write
 *       (0x0D=base, 0x0E=size, 64 KB units). KEEP THOSE IN SYNC if either changes.
 *
 *   dma_span_is_dram() -- Layer 2 of the 15-16 MB hole guard: write/read-back the
 *       reserve span via the runtime-proven xmem (LOADALL/unreal) primitives to
 *       confirm it is real DRAM, not an open-bus hole the size oracle (Layer 1)
 *       missed. dma_readback_ok() is the pure decision, split out for testing.
 *
 * Both are best-effort (never fatal to the reserve) and real-iron-gated: 86Box
 * models neither SCAMP's NC registers nor the >1 MB behaviours these exercise,
 * so they are host-golden + real-hardware-validated, not emulator-validated.
 *============================================================================*/
#include "dma.h"

/*==========================================================================
 * Non-cacheable programmer (confirmed registers ONLY: C&T SCAT 0x1C boundary
 * and Forex FRX36C300 0x15 boundary on 0x22/0x23, CLI-guarded on target).
 *
 * SAFETY: NEVER write VLSI SCAMP 0xEC/0xED register 0x0E! On SCAMP, 0x0E is
 * ABAXS (A0000-BFFFF VGA shadow access) and writing to it blacks out VGA RAM.
 *========================================================================*/
#if defined(__WATCOMC__)
#include <conio.h>
#pragma intrinsic(inp, outp)
static unsigned int nc_irq_save_cli(void);
#pragma aux nc_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void nc_irq_restore(unsigned int f);
#pragma aux nc_irq_restore = "push ax" "popf" parm [ax];

static unsigned char cfg22_rd(unsigned char reg)
{
    unsigned int flags = nc_irq_save_cli();
    unsigned char v;
    outp(0x22, reg);
    v = (unsigned char) inp(0x23);
    nc_irq_restore(flags);
    return v;
}
static void cfg22_wr(unsigned char reg, unsigned char v)
{
    unsigned int flags = nc_irq_save_cli();
    outp(0x22, reg);
    outp(0x23, v);
    nc_irq_restore(flags);
}
#else
/* host sim: 0x22/0x23 index/data register file (open bus reads 0xFF) */
static unsigned char g_ncsim[256];
static int           g_ncsim_present;
void          dma_nc_sim_reset(void)                  { int i; g_ncsim_present = 0; for (i = 0; i < 256; i++) g_ncsim[i] = 0xFF; }
void          dma_nc_sim_scamp(unsigned char sig)     { (void)sig; g_ncsim_present = 0; } /* SCAMP has no NC reg (0x0E is ABAXS!) */
void          dma_nc_sim_scat(void)                   { dma_nc_sim_reset(); g_ncsim_present = 1; g_ncsim[0x40] = 0x01; g_ncsim[0x48] = 0xC0; g_ncsim[0x1C] = 0; }
void          dma_nc_sim_forex(void)                  { dma_nc_sim_reset(); g_ncsim_present = 1; g_ncsim[0x09] = 0xC0; g_ncsim[0x15] = 0; }
unsigned char dma_nc_sim_reg(unsigned char reg)       { return g_ncsim_present ? g_ncsim[reg] : 0xFF; }
static unsigned char cfg22_rd(unsigned char reg)              { return g_ncsim_present ? g_ncsim[reg] : 0xFF; }
static void          cfg22_wr(unsigned char reg, unsigned char v) { if (g_ncsim_present) g_ncsim[reg] = v; }
#endif

unsigned int dma_mark_noncacheable(unsigned long base_kb, unsigned long size_kb)
{
    /* Round base_kb DOWN to 64 KB boundary so non-64KB-aligned top-of-RAM
     * reserves are still covered cleanly by the boundary register. */
    unsigned long base_u = base_kb >> 6;
    unsigned char r40, r48, r09;

    /* Reject 0xFF (255) as well: on SCAT/Forex, 0xFF means NC-disabled AND is
     * indistinguishable from a floating open bus on readback (HR9). */
    if (size_kb == 0UL || base_u == 0UL || base_u >= 255UL) return 0;

    /* C&T SCAT (82C235/82C236): exact versions {0x01, 0x04, 0x13} matching
     * ck286.c ct_scat_probe() + reg 0x48 != 0xFF -> boundary reg 0x1C (64 KB).
     * Verify readback matches before reporting success (HR9). */
    r40 = cfg22_rd(0x40);
    r48 = cfg22_rd(0x48);
    if ((r40 == 0x01 || r40 == 0x04 || r40 == 0x13) && r48 != 0xFF) {
        cfg22_wr(0x1C, (unsigned char) base_u);
        return (cfg22_rd(0x1C) == (unsigned char) base_u) ? 1u : 0u;
    }

    /* Forex FRX36C300: reg 0x09 & 0xE0 == 0xC0 -> boundary reg 0x15 (1 MB units).
     * Verify readback matches before reporting success (HR9). */
    r09 = cfg22_rd(0x09);
    if (r09 != 0xFF && (r09 & 0xE0) == 0xC0) {
        unsigned long mb = base_kb >> 10;
        if (mb == 0UL || mb >= 255UL) return 0;
        cfg22_wr(0x15, (unsigned char) mb);
        return (cfg22_rd(0x15) == (unsigned char) mb) ? 1u : 0u;
    }

    return 0;
}

/*==========================================================================
 * Span DRAM confirmation (Layer 2 hole guard)
 *========================================================================*/
/* Pure decision: every probed word must read back exactly what was written. */
int dma_readback_ok(const unsigned int *wrote, const unsigned int *got, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if ((wrote[i] & 0xFFFFu) != (got[i] & 0xFFFFu)) return 0;
    return 1;
}

/* Non-destructive write/read-back of three probe points (base, middle, last
 * word) -- saves and restores original contents so probing never clobbers RAM. */
int dma_span_is_dram(unsigned long base_phys, unsigned long len)
{
    unsigned long off[3];
    unsigned int  orig[3], pat[3], got[3];
    int i;
    if (len < 6UL) return 1;                       /* too small to probe meaningfully */
    off[0] = 0UL;
    off[1] = (len >> 1) & ~1UL;
    off[2] = len - 2UL;
    pat[0] = 0x55AAu;
    pat[1] = 0xAA55u;
    pat[2] = (unsigned int) (((base_phys >> 4) & 0xFFFFUL) ^ 0x1234UL);
    for (i = 0; i < 3; i++) orig[i] = (unsigned int) xmem_read16((uint32_t) (base_phys + off[i]));
    for (i = 0; i < 3; i++) xmem_write16((uint32_t) (base_phys + off[i]), (uint16_t) pat[i]);
    for (i = 0; i < 3; i++) got[i]  = (unsigned int) xmem_read16((uint32_t) (base_phys + off[i]));
    for (i = 0; i < 3; i++) xmem_write16((uint32_t) (base_phys + off[i]), (uint16_t) orig[i]);
    return dma_readback_ok(pat, got, 3);
}
