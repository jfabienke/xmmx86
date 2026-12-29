/*============================================================================
 * ext_mem.c - Extended-memory sizing + the MM_PROV_EXTENDED provider
 *
 * See ext_mem.h. The provider serves no real-mode UMA segment (extended memory
 * lives above 1 MB), so its region_count is 0 and it is located by capability
 * (mm_find_extended) rather than by mm_find()'s segment match. ext_base_kb /
 * ext_size_kb report the pool the XMS EMB allocator carves from.
 *============================================================================*/

#include "ext_mem.h"

/*--- boot-time INT 15h AH=88h capture (set by xmmeng.asm before init) ------*/
static unsigned int g_boot_ext_kb    = 0;
static int          g_boot_ext_valid = 0;

void ext_mem_set_boot_kb(unsigned int kb, int valid)
{
    g_boot_ext_kb    = kb;
    g_boot_ext_valid = valid ? 1 : 0;
}

/*--- sizing ----------------------------------------------------------------*/
#if defined(__WATCOMC__)
#include <conio.h>
#pragma intrinsic(inp, outp)        /* emit IN/OUT inline -- no inp_/outp_ lib calls */

/* INT 15h AH=88h -> DX:AX where DX = 1 if CF set (unsupported), else 0; AX = KB. */
extern unsigned long bios_ext_int15(void);
#pragma aux bios_ext_int15 =        \
    "mov  ah, 88h"                  \
    "clc"                           \
    "int  15h"                      \
    "sbb  dx, dx"                   \
    "neg  dx"                       \
    value  [dx ax]                  \
    modify [ax bx cx dx];

/* Atomic CMOS read (CLI protects index port 0x70 -> data port 0x71 from IRQs). */
static unsigned char cmos_read_cli(unsigned char reg);
#pragma aux cmos_read_cli =         \
    "pushf"                         \
    "cli"                           \
    "out  70h, al"                  \
    "in   al, 71h"                  \
    "popf"                          \
    parm   [al]                     \
    value  [al];

static unsigned long cmos_ext_kb(void)
{
    unsigned long lo = (unsigned long) cmos_read_cli(0x17);
    unsigned long hi = (unsigned long) cmos_read_cli(0x18);
    return (hi << 8) | lo;
}

unsigned long ext_mem_cmos_kb(void) { return cmos_ext_kb(); }

unsigned long ext_mem_size_kb(void)
{
    unsigned long v;
    if (g_boot_ext_valid) return (unsigned long) g_boot_ext_kb;
    v = bios_ext_int15();               /* DX != 0 => CF=1 (unsupported) */
    if (v >= 0x10000UL) return cmos_ext_kb();  /* fallback ONLY when CF=1! */
    return v;                           /* CF=0, AX=0 => genuinely 0 KB free */
}

#ifdef DMA_NIC
/* INT 15h AX=E801h -> DX:AX where DX = 1 if CF set, else AX = 1..16 MB KB.
 * Per RBIL INT 15h/E801h (N4): if AX == 0 && BX == 0, fall back to CX! */
extern unsigned long bios_ext_e801(void);
#pragma aux bios_ext_e801 =         \
    "mov  ax, 0E801h"               \
    "xor  bx, bx"                   \
    "xor  cx, cx"                   \
    "xor  dx, dx"                   \
    "clc"                           \
    "int  15h"                      \
    "jc   e801_fail"                \
    "mov  dx, ax"                   \
    "or   dx, bx"                   \
    "jnz  e801_ok"                  \
    "mov  ax, cx"                   \
    "e801_ok:"                      \
    "xor  dx, dx"                   \
    "jmp  short e801_done"          \
    "e801_fail:"                    \
    "xor  ax, ax"                   \
    "mov  dx, 1"                    \
    "e801_done:"                    \
    value  [dx ax]                  \
    modify [ax bx cx dx];

static unsigned long bios_ext_e801_kb(void)
{
    unsigned long v = bios_ext_e801();
    return (v >= 0x10000UL) ? 0UL : v;
}

unsigned long ext_hole_honoring_kb(unsigned long reported_kb)
{
    unsigned long cap  = reported_kb;
    unsigned long e801 = bios_ext_e801_kb();
    unsigned long h88;
    if (g_boot_ext_valid) {
        h88 = (unsigned long) g_boot_ext_kb;
    } else {
        unsigned long v = bios_ext_int15();
        h88 = (v >= 0x10000UL) ? 0UL : v;
    }
    if (e801 && e801 < cap) cap = e801;
    if (h88  && h88  < cap) cap = h88;
    return cap;
}
#endif /* DMA_NIC */

#else  /* ---- host build: simulated size ---- */

static unsigned long g_sim_ext_kb = 0UL;
void          ext_sim_set_kb(unsigned long kb) { g_sim_ext_kb = kb; }
unsigned long ext_mem_size_kb(void)            { return g_sim_ext_kb; }
unsigned long ext_mem_cmos_kb(void)            { return g_sim_ext_kb; }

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

#ifndef XMM_ENGINE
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
#endif /* !XMM_ENGINE */
