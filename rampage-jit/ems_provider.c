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
#include "ck_hal.h"     /* io_write_byte / bd_mem_write (the /EMSHIGH pin) */

static int          g_active;    /* 1 once EMS is provisioned                 */
static unsigned int g_frame;     /* the active page-frame segment (0 if off)  */

/* INIT-cached detection result: written by ems_detect_level() at the INIT
 * detect-thunk, read by ems_autostart() at the first INT 67h. It MUST sit in
 * _DATA, never _BSS -- the first-INT-67h BSS wipe (ems_head.asm) runs before
 * ems_autostart, so a _BSS cache would be cleared before the seed reads it.
 * Stores a 1-based board ID (bd_id) rather than a runtime near pointer so
 * /EMSHIGH blob relocation never leaves a stale pointer into the old image. */
static struct {
    unsigned char bd_id;
    unsigned int  frame;
    unsigned int  pages;
} g_det = { 0u, 0u, 1u };

/* /EMSHIGH pin state: 1 = NOT pinned (the inverted sense keeps the nonzero
 * initializer, forcing _DATA -- a zero-init would land in _BSS, which neither
 * survives the blob placement copy nor the lazy BSS-zero; same trick as
 * g_det's pages=1 above). ems_uma_pin clears it at INIT; ems_detect_level
 * re-applies the pinned-page pool exclusion on every (re-)detect, because the
 * stub re-runs DETECT on the placed blob after the in-image pin ran. */
static unsigned char g_ems_unpinned = 1u;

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
    const board_descriptor_t *bd;
    (void)tier;
    bd = bd_by_id(g_det.bd_id);
    if (bd == 0) return 0;                      /* no board detected at INIT */
    return ems_provider_init(bd, g_det.frame, g_det.pages);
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
 * full / EMS_VERSION_32=0x32 lean), or 0 if no board (EMS not presented).
 *
 * arg packs AL = tier, AH = level cap (watcall: the stub's thunk passes AX
 * through): AH == EMS_VERSION_32 is the /EMS32 option -- force the lean level
 * on a 4.0-class board, so the CODE40 tail is reclaimed and the dispatcher
 * refuses 4.0 functions. AH == 0 leaves the automatic choice. */
int ems_detect_level(int arg)
{
    int tier          = arg & 0xFF;
    unsigned char cap = (unsigned char)((arg >> 8) & 0xFF);
    const board_descriptor_t *bd;

    /* Bit 7 of AH (arg & 0x8000): stub fell back to LOW after /EMSHIGH pinned
     * window 3 -- undo the pin (unmap window 3 + restore full 4-window/full-page
     * capacity) so low-loaded EMS does not lose a window or page! (M3) */
    if ((arg & 0x8000) && !g_ems_unpinned) {
        const board_descriptor_t *pbd = bd_by_id(g_det.bd_id);
        if (pbd != 0) {
            int base = bd_window_for_seg(pbd, g_det.frame);
            unsigned int port, val;
            if (base >= 0 && bd_unmap_io(pbd, (unsigned char)(base + EMS_PHYS_PAGES - 1u),
                                         &port, &val)) {
                io_write_byte(port, (unsigned char)val);
            }
        }
        g_ems_unpinned  = 1u;
        g_ems_win_avail = EMS_PHYS_PAGES;
        g_det.bd_id     = 0u;
    }

    /* If /EMSHIGH already pinned window 3 into the live engine's residency
     * page, DO NOT re-run bd_count_pages() -- mapping page cnt-1 into window 0
     * aliases the live engine at window 3 and clobbers byte 0 (`jmp xms_entry`)!
     * g_det (in _DATA, storing relocation-safe bd_id) was populated by ems_uma_pin(). */
    if (!g_ems_unpinned && g_det.bd_id != 0u) {
        g_ems_level = (g_det.pages >= EMS_AUTO_40_MIN_PAGES)
                    ? EMS_VERSION_BCD : EMS_VERSION_32;
        if ((cap & 0x7Fu) == EMS_VERSION_32)
            g_ems_level = EMS_VERSION_32;
        return (int)g_ems_level;
    }

    bd = bd_detect(tier);
    g_det.bd_id = bd_to_id(bd);
    if (bd == 0 || g_det.bd_id == 0u) {             /* no recognized board */
        g_det.bd_id = 0u;
        g_det.frame = 0;
        g_det.pages = 0;
        return 0;
    }
    g_det.frame = bd->frame_seg;
    g_det.pages = installed_pages(bd);
    if (!g_ems_unpinned && g_det.pages)             /* /EMSHIGH: the pinned page  */
        g_det.pages -= 1u;                          /* never enters the EMS pool  */
    g_ems_level = (g_det.pages >= EMS_AUTO_40_MIN_PAGES)
                ? EMS_VERSION_BCD : EMS_VERSION_32;
    if ((cap & 0x7Fu) == EMS_VERSION_32)            /* /EMS32: force lean         */
        g_ems_level = EMS_VERSION_32;
    return (int)g_ems_level;
}

unsigned int ems_uma_pin(int arg)
{
    const board_descriptor_t *bd;
    unsigned int cnt, port, val;
    int base;

    /* ems_uma_pin runs BEFORE uma_find (engine not yet pinned in window 3):
     * clear any prior pin state (incl. window count) so retries probe fresh. */
    g_ems_unpinned  = 1u;
    g_ems_win_avail = EMS_PHYS_PAGES;
    g_det.bd_id     = 0u;

    if (ems_detect_level(arg) == 0) return 0;
    bd  = bd_by_id(g_det.bd_id);
    if (bd == 0 || bd_frame_excluded(g_det.frame)) return 0;
    cnt = g_det.pages;                     /* installed count (pre-exclusion)  */
    if (cnt < 2u) return 0;                /* >= 1 pool page + the pinned one  */

    base = bd_window_for_seg(bd, g_det.frame);
    if (base < 0) return 0;
    if (!bd_map_io(bd, (unsigned char)(base + EMS_PHYS_PAGES - 1u),
                   cnt - 1u, &port, &val))
        return 0;                          /* JIT-only family (AST/Kingston):
                                            * no direct map -> no pin, by design */
    io_write_byte(port, (unsigned char) val);

    /* Scrub probe residue at the claim's first bytes (uma_find's 55AA
     * option-ROM pre-check must not misread the fresh page). */
    bd_mem_write(g_det.frame + 0x0C00u, 0u, 0u);
    bd_mem_write(g_det.frame + 0x0C00u, 1u, 0u);

    g_ems_unpinned  = 0u;
    g_det.pages     = cnt - 1u;            /* pool excludes the pinned page    */
    g_ems_win_avail = (unsigned char)(EMS_PHYS_PAGES - 1u);
    /* level may legitimately cross the 4.0 threshold at cnt-1: recompute
     * exactly as detect does (incl. the /EMS32 cap). */
    g_ems_level = (g_det.pages >= EMS_AUTO_40_MIN_PAGES)
                ? EMS_VERSION_BCD : EMS_VERSION_32;
    if ((unsigned char)((arg >> 8) & 0xFF) == EMS_VERSION_32)
        g_ems_level = EMS_VERSION_32;

    return g_det.frame + 0x0C00u;          /* claim = window 3 (16 KB)         */
}

#if defined(__WATCOMC__)
#pragma code_seg ( )                      /* back to default _TEXT */
#endif
