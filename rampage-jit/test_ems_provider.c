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

    /* --- ems_autostart: no board present -> EMS stays absent --- */
    cksim_reset();
    cksim_board_clear();
    check("autostart, no board -> 0",      ems_autostart(0) == 0);
    check("  inactive (no false EMS)",     ems_provider_active() == 0);

    /* --- ems_autostart: EMS-5150T present -> recognized + provisioned --- */
    cksim_reset();
    cksim_board_install(0x0208, 1 /*high-offset*/, 4, 127);
    check("autostart finds EMS-5150T -> 1", ems_autostart(0) == 1);
    check("  active",                      ems_provider_active() == 1);
    check("  frame == D000 (fixed)",       ems_provider_frame() == 0xD000u);
    check("  sized to board capacity 128", ems_page_count(&total, &avail) == EMS_OK
                                           && total == 128u);

    printf("\n--------------------------------------------\n");
    printf("EMS provider tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
