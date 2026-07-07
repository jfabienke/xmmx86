/*============================================================================
 * ext_mem.c - Extended-memory sizing + the MM_PROV_EXTENDED provider
 *
 * See ext_mem.h. The provider serves no real-mode UMA segment (extended memory
 * lives above 1 MB), so its region_count is 0 and it is located by capability
 * (mm_find_extended) rather than by mm_find()'s segment match. ext_base_kb /
 * ext_size_kb report the pool the XMS EMB allocator carves from.
 *============================================================================*/

#include "ext_mem.h"

/*--- sizing ----------------------------------------------------------------*/
#if defined(__WATCOMC__)
#include <conio.h>
#pragma intrinsic(inp, outp)        /* emit IN/OUT inline -- no inp_/outp_ lib calls */

/* INT 15h AH=88h -> AX = KB of contiguous extended memory above 1 MB; CF set if
 * the call is unsupported. We run at device-init, before any XMM hooks INT 15h,
 * so the BIOS value is the true installed size.
 *
 * A #pragma aux inline INT replaces int86(): issuing this one software interrupt
 * directly avoids dragging the C runtime's general INT-dispatch machinery
 * (int86_/int86x_/_DoINTR_/segread_/__PIA, ~900 bytes) into the resident engine.
 * Returns DX:AX as an unsigned long -- DX = 1 if CF was set (unsupported), else 0;
 * AX = KB of extended memory. */
extern unsigned long bios_ext_int15(void);
#pragma aux bios_ext_int15 =        \
    "mov  ah, 88h"                  \
    "int  15h"                      \
    "sbb  dx, dx"                   \
    "neg  dx"                       \
    value  [dx ax]                  \
    modify [ax bx cx dx];

static unsigned long bios_ext_kb(void)
{
    unsigned long v = bios_ext_int15();   /* DX:AX; DX != 0 means CF set (unsupported) */
    return (v >= 0x10000UL) ? 0UL : v;
}

/* CMOS extended-memory size (KB): register 0x17 low byte, 0x18 high byte. */
static unsigned char cmos_read(unsigned char reg)
{
    outp(0x70, reg);
    return (unsigned char) inp(0x71);
}

static unsigned long cmos_ext_kb(void)
{
    unsigned long lo = (unsigned long) cmos_read(0x17);
    unsigned long hi = (unsigned long) cmos_read(0x18);
    return (hi << 8) | lo;
}

unsigned long ext_mem_size_kb(void)
{
    unsigned long kb = bios_ext_kb();   /* preferred: the documented BIOS call */
    if (kb == 0UL) kb = cmos_ext_kb();  /* fallback: raw CMOS                   */
    return kb;
}

#ifdef DMA_NIC
/* INT 15h AX=E801h -> AX = KB of extended memory in the 1-16 MB range (BX = 64 KB
 * blocks above 16 MB, which we ignore -- ISA DMA can't reach past 16 MB anyway).
 * E801's 1-16 MB field is split precisely at the 15-16 MB hole boundary, so it is
 * our hole-honoring cap. CF set (DX=1 here) => unsupported (pre-~1994 BIOS). */
extern unsigned long bios_ext_e801(void);
#pragma aux bios_ext_e801 =         \
    "mov  ax, 0E801h"               \
    "int  15h"                      \
    "sbb  dx, dx"                   \
    "neg  dx"                       \
    value  [dx ax]                  \
    modify [ax bx cx dx];

static unsigned long bios_ext_e801_kb(void)
{
    unsigned long v = bios_ext_e801();   /* DX:AX; DX != 0 => CF (unsupported) */
    return (v >= 0x10000UL) ? 0UL : v;
}

unsigned long ext_hole_honoring_kb(unsigned long reported_kb)
{
    unsigned long cap  = reported_kb;
    unsigned long e801 = bios_ext_e801_kb();   /* 1-16 MB extent, honors the hole */
    unsigned long h88  = bios_ext_kb();        /* contiguous, stops at first hole  */
    if (e801 && e801 < cap) cap = e801;        /* clamp only; never raise          */
    if (h88  && h88  < cap) cap = h88;
    return cap;
}
#endif /* DMA_NIC */

#else  /* ---- host build: simulated size ---- */

static unsigned long g_sim_ext_kb = 0UL;
void          ext_sim_set_kb(unsigned long kb) { g_sim_ext_kb = kb; }
unsigned long ext_mem_size_kb(void)            { return g_sim_ext_kb; }

#ifdef DMA_NIC
static unsigned long g_sim_e801_kb = 0UL;   /* 0 = oracle absent */
static unsigned long g_sim_h88_kb  = 0UL;
void ext_sim_set_oracles(unsigned long e801_kb, unsigned long h88_kb)
{ g_sim_e801_kb = e801_kb; g_sim_h88_kb = h88_kb; }
unsigned long ext_hole_honoring_kb(unsigned long reported_kb)
{
    unsigned long cap = reported_kb;
    if (g_sim_e801_kb && g_sim_e801_kb < cap) cap = g_sim_e801_kb;
    if (g_sim_h88_kb  && g_sim_h88_kb  < cap) cap = g_sim_h88_kb;
    return cap;
}
#endif /* DMA_NIC */

#endif

unsigned long ext_mem_base_kb(void) { return 1024UL; }   /* extended memory starts at 1 MB */

/*--- MM_PROV_EXTENDED provider ---------------------------------------------*/
typedef struct {
    unsigned long base_kb;
    unsigned long size_kb;
} ext_priv_t;

static ext_priv_t g_ext_priv;   /* one extended pool on a 286 */

static int ext_probe(mm_provider_t *self)
{
    ext_priv_t *p = (ext_priv_t *) self->priv;
    return (p && p->size_kb > 0UL) ? 1 : 0;
}

static unsigned long ext_base(mm_provider_t *self)
{
    ext_priv_t *p = (ext_priv_t *) self->priv;
    return p ? p->base_kb : 0UL;
}

static unsigned long ext_size(mm_provider_t *self)
{
    ext_priv_t *p = (ext_priv_t *) self->priv;
    return p ? p->size_kb : 0UL;
}

int mm_extended(mm_provider_t *out, const char *name,
                unsigned long base_kb, unsigned long size_kb)
{
    if (!out) return MM_ERR_PARAM;

    g_ext_priv.base_kb = base_kb;
    g_ext_priv.size_kb = size_kb;

    out->name         = name ? name : "extended memory";
    out->klass        = MM_PROV_EXTENDED;
    out->caps         = MM_CAP_EXTENDED;
    out->page_kb      = 0;
    out->probe        = ext_probe;
    out->init         = mm_stub_init;
    out->done         = mm_stub_done;
    out->region_count = mm_stub_region_count;   /* serves no UMA segment */
    out->region_get   = mm_stub_region_get;
    out->block_set    = mm_stub_block_set;
    out->block_get    = mm_stub_block_get;
    out->map_page     = mm_stub_map_page;
    out->unmap_window = mm_stub_unmap_window;
    out->window_count = 0;
    out->max_page     = 0;
    out->nc_set       = mm_stub_nc_set;
    out->ext_base_kb  = ext_base;
    out->ext_size_kb  = ext_size;
    out->priv         = &g_ext_priv;
    return MM_OK;
}

int mm_extended_autodetect(mm_provider_t *out)
{
    unsigned long kb = ext_mem_size_kb();
    if (kb == 0UL) return MM_UNSUP;             /* no extended memory present */
    return mm_extended(out, "extended memory (INT 15h/88h)", ext_mem_base_kb(), kb);
}

mm_provider_t *mm_find_extended(void)
{
    int n = mm_provider_count();
    int i;
    for (i = 0; i < n; i++) {
        mm_provider_t *p = mm_provider_at(i);
        if (p && (p->caps & MM_CAP_EXTENDED)) return p;
    }
    return 0;
}
