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
 * SCAMP non-cacheable programmer
 *========================================================================*/
#if defined(__WATCOMC__)
#include <conio.h>
#pragma intrinsic(inp, outp)
static unsigned char scamp_rd(unsigned char reg)              { outp(0xEC, reg); return (unsigned char) inp(0xED); }
static void          scamp_wr(unsigned char reg, unsigned char v) { outp(0xEC, reg); outp(0xED, v); }
#else
/* host sim: a tiny 0xEC/0xED index/data register file (open bus reads 0xFF) */
static unsigned char g_ncsim[256];
static int           g_ncsim_present;
void          dma_nc_sim_reset(void)                  { int i; g_ncsim_present = 0; for (i = 0; i < 256; i++) g_ncsim[i] = 0; }
void          dma_nc_sim_scamp(unsigned char sig)     { g_ncsim_present = 1; g_ncsim[0] = sig; }
unsigned char dma_nc_sim_reg(unsigned char reg)       { return g_ncsim[reg]; }
static unsigned char scamp_rd(unsigned char reg)              { return g_ncsim_present ? g_ncsim[reg] : 0xFF; }
static void          scamp_wr(unsigned char reg, unsigned char v) { if (g_ncsim_present) g_ncsim[reg] = v; }
#endif

unsigned int dma_mark_noncacheable(unsigned long base_kb, unsigned long size_kb)
{
    unsigned char r0     = scamp_rd(0x00);
    unsigned long base_u = base_kb >> 6;          /* 64 KB units */
    unsigned long size_u = size_kb >> 6;
    if (r0 == 0xFF || (r0 & 0xF8) != 0xD0) return 0;             /* not SCAMP (c12_probe) */
    if ((base_kb & 63UL) || (size_kb & 63UL))  return 0;         /* must be 64 KB aligned */
    if (base_u > 255UL || size_u == 0UL || size_u > 255UL) return 0;
    scamp_wr(0x0D, (unsigned char) base_u);       /* base, 64 KB units (scamp_nc_write) */
    scamp_wr(0x0E, (unsigned char) size_u);       /* size, 64 KB units */
    return 1;                                     /* marked */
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

/* Write/read-back three probe points (base, middle, last word) with two
 * complementary patterns + an address-derived word -- catches open bus (0xFFFF),
 * stuck bits, and small-aperture aliasing. Uses xmem (runtime-proven LOADALL on
 * 286 / unreal on 386). Caller gates 286 out (LOADALL ext reads hang on 86Box).
 * We do NOT restore: the reserve span has no live contents at reserve time.
 * Returns 1 = round-tripped (DRAM), 0 = mismatch (open-bus hole / aperture). */
int dma_span_is_dram(unsigned long base_phys, unsigned long len)
{
    unsigned long off[3];
    unsigned int  pat[3], got[3];
    int i;
    if (len < 6UL) return 1;                       /* too small to probe meaningfully */
    off[0] = 0UL;
    off[1] = (len >> 1) & ~1UL;
    off[2] = len - 2UL;
    pat[0] = 0x55AAu;
    pat[1] = 0xAA55u;
    pat[2] = (unsigned int) (((base_phys >> 4) & 0xFFFFUL) ^ 0x1234UL);
    for (i = 0; i < 3; i++) xmem_write16((uint32_t) (base_phys + off[i]), (uint16_t) pat[i]);
    for (i = 0; i < 3; i++) got[i] = (unsigned int) xmem_read16((uint32_t) (base_phys + off[i]));
    return dma_readback_ok(pat, got, 3);
}
