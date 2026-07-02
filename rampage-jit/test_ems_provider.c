/*============================================================================
 * test_ems_provider.c - host test: INIT-time EMS provisioning (ems_provider.c)
 *
 * Exercises ems_provider_init's decisions (no board / bad frame / zero pages ->
 * inactive; valid -> active) and that, once active, the seeded manager actually
 * works end-to-end through the real board JIT backend (alloc + map).
 *
 * Build: cc -std=c89 -o t ems_provider.c ems_board.c ems_core.c ems_move.c \
 *            ems_conv.c board.c jit.c test_ems_provider.c
 *============================================================================*/

#include <stdio.h>
#include "ems.h"
#include "ems_board.h"
#include "board.h"
#include "ck_hal.h"   /* cksim_board_* to stage a board for ems_autostart */

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

int main(void)
{
    unsigned int total, avail, h;

    printf("=== EMS provider INIT seeding (host) ===\n\n");

    /* --- no board recognized -> inactive --- */
    check("no board -> not provisioned",  ems_provider_init(0, 0xE000u, 128u) == 0);
    check("  inactive",                    ems_provider_active() == 0);
    check("  status reports unavailable",  ems_status() == EMS_ERR_HARDWARE);

    /* --- bad frame (conventional segment) -> inactive --- */
    check("frame 0x4000 (conv) -> rejected",
          ems_provider_init(&board_lotech_2mb, 0x4000u, 128u) == 0);
    check("  inactive after bad frame",    ems_provider_active() == 0);

    /* --- misaligned frame -> inactive --- */
    check("frame 0xE100 (unaligned) -> rejected",
          ems_provider_init(&board_lotech_2mb, 0xE100u, 128u) == 0);

    /* --- zero pages -> inactive --- */
    check("zero pages -> rejected",
          ems_provider_init(&board_lotech_2mb, 0xE000u, 0u) == 0);

    /* --- valid: Lo-tech at E000, 128 pages --- */
    check("valid board+frame -> provisioned",
          ems_provider_init(&board_lotech_2mb, 0xE000u, 128u) == 1);
    check("  active",                      ems_provider_active() == 1);
    check("  frame recorded == E000",      ems_provider_frame() == 0xE000u);
    check("  41h frame seg == E000",       ems_frame_segment() == 0xE000u);
    check("  status OK",                   ems_status() == EMS_OK);
    check("  page count == 128",           ems_page_count(&total, &avail) == EMS_OK
                                           && total == 128u && avail == 128u);

    /* --- the seeded manager works through the real board JIT backend --- */
    check("alloc 4 pages",                 ems_alloc(4u, &h) == EMS_OK);
    check("map L0 -> window 0",            ems_map_page(h, 0u, 0u) == EMS_OK);
    check("map L3 -> window 3",            ems_map_page(h, 3u, 3u) == EMS_OK);

    /* --- frame_seg == 0 defaults to the board descriptor's frame --- */
    check("frame 0 defaults to bd frame",
          ems_provider_init(&board_lotech_2mb, 0u, 64u) == 1
          && ems_provider_frame() == board_lotech_2mb.frame_seg);

    /* --- re-init with no board tears the provider back down --- */
    check("re-init no board -> inactive",  ems_provider_init(0, 0u, 0u) == 0);
    check("  status unavailable again",    ems_status() == EMS_ERR_HARDWARE);

    /* --- ems_autostart: no board present -> EMS stays absent (detect first, as
     *     the real INIT detect-thunk runs before the first-INT-67h autostart) --- */
    cksim_reset();
    cksim_board_clear();
    (void)ems_detect_level(0);             /* caches "no board" */
    check("autostart, no board -> 0",      ems_autostart(0) == 0);
    check("  inactive (no false EMS)",     ems_provider_active() == 0);

    /* --- ems_autostart: EMS-5150T present -> recognized + provisioned --- */
    cksim_reset();
    cksim_board_install(0x0208, 1 /*high-offset*/, 4, 127);
    (void)ems_detect_level(0);             /* caches board+frame+pages for the seed */
    check("autostart finds EMS-5150T -> 1", ems_autostart(0) == 1);
    check("  active",                      ems_provider_active() == 1);
    check("  frame == D000 (fixed)",       ems_provider_frame() == 0xD000u);
    check("  sized to board capacity 128", ems_page_count(&total, &avail) == EMS_OK
                                           && total == 128u);

    /* === auto API-level from INSTALLED RAM (the LTEMM-style reclaim trigger) === */

    /* no board -> level 0, EMS not presented */
    cksim_reset();
    cksim_board_clear();
    check("detect_level no board -> 0",        ems_detect_level(0) == 0);

    /* fully-stuffed 2MB EMS-5150T (128 pages >= 64) -> full 4.0 */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    check("detect_level full 2MB -> 4.0",      ems_detect_level(0) == EMS_VERSION_BCD);
    check("  g_ems_level == 0x40",             g_ems_level == EMS_VERSION_BCD);

    /* half-populated 512KB (32 pages < 64) -> lean 3.2 */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    cksim_board_set_installed(32u);
    check("detect_level 512KB -> lean 3.2",    ems_detect_level(0) == EMS_VERSION_32);
    check("  g_ems_level == 0x32",             g_ems_level == EMS_VERSION_32);

    /* boundary: exactly 1MB (64 pages) -> still full 4.0 */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    cksim_board_set_installed(64u);
    check("detect_level 1MB boundary -> 4.0",  ems_detect_level(0) == EMS_VERSION_BCD);

    /* autostart on a partial board sizes the provider to INSTALLED pages, not the
     * descriptor ceiling -- so it never advertises RAM the board cannot back */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    cksim_board_set_installed(32u);
    (void)ems_detect_level(0);                 /* caches the 32-page result for the seed */
    check("autostart 512KB -> provisioned",    ems_autostart(0) == 1);
    check("  sized to installed 32 pages",     ems_page_count(&total, &avail) == EMS_OK
                                               && total == 32u);
    g_ems_level = EMS_VERSION_BCD;             /* restore default for any later use */

    /* --- /EMS32 (level cap via arg AH) + /EMSHIGH (ems_uma_pin) ------------
     * Pin state (g_ems_unpinned, g_ems_win_avail) is sticky by design, so
     * these run LAST. */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    cksim_board_set_installed(128u);
    check("/EMS32 cap: AH=32h forces lean on a 4.0 board",
          ems_detect_level(0 | (0x32 << 8)) == EMS_VERSION_32);
    check("  AH=0 stays automatic 4.0",
          ems_detect_level(0) == EMS_VERSION_BCD);

    {
        unsigned int claim, cnt;

        claim = ems_uma_pin(0);
        check("/EMSHIGH pin: claim = frame + 0C00h (window 3)",
              claim == 0xD000u + 0x0C00u);
        check("  mappable count drops to 3 (fn 58h)",
              ems_mappable_count(&cnt) == EMS_OK && cnt == 3u);
        check("  autostart pool excludes the pinned page",
              ems_autostart(0) == 1
              && ems_page_count(&total, &avail) == EMS_OK && total == 127u);
        check("  re-detect keeps the exclusion (stub re-runs DETECT after placement)",
              ems_detect_level(0) != 0
              && ems_autostart(0) == 1
              && ems_page_count(&total, &avail) == EMS_OK && total == 127u);

        check("  alloc still works on the reduced pool", ems_alloc(2u, &h) == EMS_OK);
        check("  map to window 2 still allowed", ems_map_page(h, 0u, 2u) == EMS_OK);
        check("  map to window 3 REFUSED (pinned)",
              ems_map_page(h, 1u, 3u) == EMS_ERR_PHYS_RANGE);
        {
            unsigned int snap[EMS_PHYS_PAGES];
            ems_phys_snapshot(snap);
            check("  phys restore never touches the pinned window",
                  ems_phys_restore(snap) == EMS_OK);
        }
    }

    /* a board too small to give up a page must refuse the pin */
    g_ems_win_avail = EMS_PHYS_PAGES;          /* reset for the refusal case  */
    cksim_reset();
    cksim_board_install(0x0208, 1, 4, 127);
    cksim_board_set_installed(1u);
    check("/EMSHIGH pin refused on a 1-page board", ems_uma_pin(0) == 0u);

    g_ems_level     = EMS_VERSION_BCD;         /* restore defaults            */
    g_ems_win_avail = EMS_PHYS_PAGES;

    printf("\n--------------------------------------------\n");
    printf("EMS provider tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
