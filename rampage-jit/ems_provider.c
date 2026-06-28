/*============================================================================
 * ems_provider.c - INIT-time seeding of the EMS provider (tier-0)
 *
 * The bridge the resident INIT path calls once it has (1) recognized a
 * compatible bank-switched board and (2) reserved a free 64 KB page-frame
 * window in the UMA (the same UMA discovery as #74). ems_provider_init()
 * validates the frame, binds the board JIT backend, and resets the manager --
 * after which INT 67h is live. Pure C (the asm does only the vector hook +
 * device chain), so the provisioning decision is host-testable.
 *
 * Two-phase, cold/warm split (so the detect machinery is reclaimable):
 *   - ems_detect_level() runs at the stub's INIT detect-thunk: it recognizes a
 *     board, RAM-probes its installed pages, picks the API level, and CACHES the
 *     result (board + frame + pages) for the seed. It and all of board_detect.c
 *     live in the CODEINIT segment, which the stub drops from the resident image
 *     after INIT -- nothing here is called again at run time.
 *   - ems_autostart() runs (resident) on the first INT 67h and seeds purely from
 *     the cache; it must NOT reference the detect code, or the linker would pull
 *     that code back into the resident segment.
 *
 * EMS is tier-0 only and opt-in (/EMS); the INIT path simply does not call this
 * on 286+ or without the option, and a return of 0 means "EMS not provisioned"
 * (no board, no valid frame, or no pages) -- INIT then skips the INT 67h hook
 * and the EMMXXXX0 device chain. See docs/EMS_DESIGN.md.
 *============================================================================*/

#include "ems.h"
#include "ems_board.h"
#include "board.h"

static int          g_active;    /* 1 once EMS is provisioned                 */
static unsigned int g_frame;     /* the active page-frame segment (0 if off)  */

/* INIT-cached detection result: written by ems_detect_level() at the INIT
 * detect-thunk, read by ems_autostart() at the first INT 67h. It MUST sit in
 * _DATA, never _BSS -- the first-INT-67h BSS wipe (ems_head.asm) runs before
 * ems_autostart, so a _BSS cache would be cleared before the seed reads it. The
 * non-zero member initializer forces the whole aggregate into _DATA (the same
 * reason g_ems_level survives). `bd == 0` means "no board detected". */
static struct {
    const board_descriptor_t *bd;
    unsigned int              frame;
    unsigned int              pages;
} g_det = { 0, 0, 1u };

/* A valid 64 KB EMS page frame sits in the UMA, is 16 KB-aligned, and its four
 * windows fit below 1 MB. (Whether the window is actually free is the UMA
 * scanner's job; here we just sanity-check the segment INIT hands us.) */
static int frame_ok(unsigned int seg)
{
    if (seg < 0xA000u)                                          return 0;
    if (seg & 0x03FFu)                                          return 0;  /* 16 KB-aligned */
    if ((unsigned long)seg + EMS_PHYS_PAGES * 0x400u > 0x10000UL) return 0; /* fits < 1 MB */
    return 1;
}

/* Seed the manager from a recognized board + reserved frame + board page count.
 * frame_seg == 0 takes the board descriptor's default frame. Returns 1 if EMS
 * is now provisioned (INT 67h should be hooked + EMMXXXX0 chained), else 0. */
int ems_provider_init(const board_descriptor_t *bd, unsigned int frame_seg,
                      unsigned int total_pages)
{
    g_active = 0;
    g_frame  = 0;
    ems_backend_set(0, 0u, 0u);                 /* tear down any prior provider */

    if (bd == 0)                  return 0;     /* no board recognized        */
    if (frame_seg == 0)           frame_seg = bd->frame_seg;
    if (!frame_ok(frame_seg))     return 0;     /* no usable page frame       */
    if (total_pages == 0)         return 0;     /* board reports no pages      */

    ems_board_install(bd, frame_seg, total_pages);
    if (ems_status() != EMS_OK)   return 0;     /* backend bind failed (e.g. window off board) */
    ems_init();

    g_active = 1;
    g_frame  = frame_seg;
    return 1;
}

/* INIT one-shot (resident): bring EMS up over the board cached by the INIT
 * detect-thunk. Runs on the first INT 67h, AFTER the detect code (CODEINIT) has
 * been reclaimed, so it seeds purely from g_det -- it must not call bd_detect /
 * installed_pages (that would drag the detect code back into the resident
 * image). Returns 1 if EMS is now provisioned, 0 if no board was cached. */
int ems_autostart(int tier)
{
    (void)tier;
    if (g_det.bd == 0) return 0;                /* no board detected at INIT */
    return ems_provider_init(g_det.bd, g_det.frame, g_det.pages);
}

/* INIT queries: did EMS come up, and at which frame? (asm uses these to decide
 * whether to hook INT 67h / chain the device, and to fill 41h's frame.) */
int          ems_provider_active(void) { return g_active; }
unsigned int ems_provider_frame(void)  { return g_frame; }

/*============================================================================
 * INIT-only detect machinery (CODEINIT): reclaimed by the stub after INIT.
 * Nothing below is called at run time -- ems_detect_level caches its result for
 * the resident ems_autostart above, and the stub drops this segment (and all of
 * board_detect.c) from the resident image once the detect-thunk returns.
 *============================================================================*/
#if defined(__WATCOMC__)
#pragma code_seg ( "EMS_INIT_TEXT", "CODEINIT" )
#endif

/* Board capacity ceiling in 16 KB pages (descriptor max_page+1): the FALLBACK
 * page count for a non-probeable family (AST / no UMA frame). For probeable
 * boards installed_pages() supersedes this with the RAM-probed installed count
 * (board_detect.c bd_count_pages). ems_board_install caps to this ceiling and
 * EMS_MAX_PAGES. */
static unsigned int autosize_pages(const board_descriptor_t *bd)
{
    unsigned long n = (unsigned long)bd->max_page + 1u;
    if (n > EMS_MAX_PAGES) n = EMS_MAX_PAGES;
    return (unsigned int)n;
}

/* Installed-RAM size in 16 KB pages: probe the board's populated pages
 * (bd_count_pages), and fall back to the descriptor ceiling for a non-probeable
 * family (AST / no UMA frame) where the probe returns 0. This is the accurate
 * page count -- it both seeds the provider (so it never advertises pages the
 * board can't back) and drives the auto API-level choice (a partially-stuffed
 * board < 1 MB gets lean EMS 3.2). Capped to EMS_MAX_PAGES. */
static unsigned int installed_pages(const board_descriptor_t *bd)
{
    unsigned int n = bd_count_pages(bd);
    if (n == 0)              n = autosize_pages(bd);   /* non-probeable -> ceiling */
    if (n > EMS_MAX_PAGES)   n = EMS_MAX_PAGES;
    return n;
}

/* INIT detect-probe (runs at the stub's offset-3 entry, BEFORE any seeding):
 * recognize a slot-eligible board and auto-pick the EMS API level from its
 * INSTALLED RAM (bd_count_pages, not the descriptor ceiling) -- the automatic
 * form of LTEMM's API-level reclaim: a board with < 1 MB populated gets lean
 * 3.2 and its 4.0 handler tail is reclaimed at INIT. Caches the board + frame +
 * page count for the lazy ems_autostart, sets g_ems_level (which drives 46h's
 * version + the dispatcher's 4.0 gate), and returns it (EMS_VERSION_BCD=0x40
 * full / EMS_VERSION_32=0x32 lean), or 0 if no board (EMS not presented). */
int ems_detect_level(int tier)
{
    const board_descriptor_t *bd = bd_detect(tier);

    g_det.bd = bd;
    if (bd == 0) {                                  /* no recognized board */
        g_det.frame = 0;
        g_det.pages = 0;
        return 0;
    }
    g_det.frame = bd->frame_seg;
    g_det.pages = installed_pages(bd);
    g_ems_level = (g_det.pages >= EMS_AUTO_40_MIN_PAGES)
                ? EMS_VERSION_BCD : EMS_VERSION_32;
    return (int)g_ems_level;
}

#if defined(__WATCOMC__)
#pragma code_seg ( )                      /* back to default _TEXT */
#endif
