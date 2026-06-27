/*============================================================================
 * test_ems.c - host test: LIM EMS 3.2 handle/page manager (ems_core.c)
 *
 * Drives the manager through a recording mock backend (no hardware): page
 * accounting, handle alloc/dealloc + exhaustion, logical->board mapping with
 * range checks, page-map save/restore, and the hardware-error path.
 *
 * Build: cc -std=c89 -o t ems_core.c test_ems.c
 *============================================================================*/

#include <stdio.h>
#include "ems.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

/*--- recording mock backend ------------------------------------------------*/
static unsigned int  mock_board[EMS_PHYS_PAGES];  /* last board page per window */
static int           mock_calls;
static int           mock_fail;

static unsigned char mock_map(unsigned int board, unsigned char window)
{
    if (mock_fail) return EMS_ERR_HARDWARE;
    mock_calls++;
    if (window < EMS_PHYS_PAGES) mock_board[window] = board;
    return EMS_OK;
}

int main(void)
{
    unsigned int  total, avail, h1, h2, h3, pages, cnt, n;
    unsigned int  hl[EMS_MAX_HANDLES], pg[EMS_MAX_HANDLES];
    unsigned char bcd;

    printf("=== LIM EMS 3.2 handle/page manager (host) ===\n\n");

    /* 8 board pages (128 KB), page frame at E000:0000 */
    ems_backend_set(mock_map, 8u, 0xE000u);
    ems_init();

    /* --- accounting / identity --- */
    check("status ok (backend present)",  ems_status() == EMS_OK);
    check("frame segment == E000h",        ems_frame_segment() == 0xE000u);
    check("version == 3.2 (0x32)",         ems_version(&bcd) == EMS_OK && bcd == 0x32u);
    check("page count 8 total / 8 avail",  ems_page_count(&total, &avail) == EMS_OK
                                           && total == 8u && avail == 8u);

    /* --- allocation guards --- */
    check("alloc 0 -> ZERO_PAGES",         ems_alloc(0u, &h1) == EMS_ERR_ZERO_PAGES);
    check("alloc 9 -> TOTAL_EXCEEDED",     ems_alloc(9u, &h1) == EMS_ERR_TOTAL_EXCEEDED);

    /* --- allocate two handles (first-free: h1=pages0..2, h2=pages3..7) --- */
    check("alloc 3 -> handle 1",           ems_alloc(3u, &h1) == EMS_OK && h1 == 1u);
    check("  avail now 5",                 ems_page_count(&total, &avail) == EMS_OK && avail == 5u);
    check("  handle 1 owns 3 pages",       ems_handle_pages(h1, &pages) == EMS_OK && pages == 3u);
    check("  handle count == 1",           ems_handle_count(&cnt) == EMS_OK && cnt == 1u);

    check("alloc 5 -> handle 2",           ems_alloc(5u, &h2) == EMS_OK && h2 == 2u);
    check("  avail now 0",                 ems_page_count(&total, &avail) == EMS_OK && avail == 0u);
    check("alloc 1 (none free) -> AVAIL",  ems_alloc(1u, &h3) == EMS_ERR_AVAIL_EXCEEDED);

    /* --- mapping --- */
    check("map h1 L0 -> window 0",         ems_map_page(h1, 0u, 0u) == EMS_OK);
    check("  window 0 holds board page 0", ems_window_board_page(0u) == 0u && mock_board[0] == 0u);
    check("map h1 L2 -> window 1",         ems_map_page(h1, 2u, 1u) == EMS_OK);
    check("  window 1 holds board page 2", ems_window_board_page(1u) == 2u && mock_board[1] == 2u);

    check("map h1 L3 -> LOG_RANGE",        ems_map_page(h1, 3u, 0u) == EMS_ERR_LOG_RANGE);
    check("map h1 -> window 4 -> PHYS",    ems_map_page(h1, 0u, 4u) == EMS_ERR_PHYS_RANGE);
    check("map bad handle -> INVALID",     ems_map_page(7u, 0u, 0u) == EMS_ERR_INVALID_HANDLE);

    /* --- save / restore page map --- */
    check("save h1 map ok",                ems_save_map(h1) == EMS_OK);
    check("save h1 again -> SAVE_DUP",     ems_save_map(h1) == EMS_ERR_SAVE_DUP);
    /* clobber window 0 with one of h2's pages, then restore h1's snapshot */
    check("map h2 L0 -> window 0",         ems_map_page(h2, 0u, 0u) == EMS_OK
                                           && ems_window_board_page(0u) == 3u);
    check("restore h1 map ok",             ems_restore_map(h1) == EMS_OK);
    check("  window 0 back to board 0",    ems_window_board_page(0u) == 0u);
    check("restore again -> RESTORE_NONE", ems_restore_map(h1) == EMS_ERR_RESTORE_NONE);

    /* --- dealloc + introspection --- */
    check("dealloc h1 ok",                 ems_dealloc(h1) == EMS_OK);
    check("  avail back to 3",             ems_page_count(&total, &avail) == EMS_OK && avail == 3u);
    check("  handle_pages(h1) -> INVALID", ems_handle_pages(h1, &pages) == EMS_ERR_INVALID_HANDLE);
    check("dealloc h1 again -> INVALID",   ems_dealloc(h1) == EMS_ERR_INVALID_HANDLE);

    check("all-handle-pages lists h2",     ems_all_handle_pages(hl, pg, EMS_MAX_HANDLES, &n) == EMS_OK
                                           && n == 1u && hl[0] == h2 && pg[0] == 5u);

    /* --- hardware error path --- */
    mock_fail = 1;
    check("map under hw fault -> HARDWARE", ems_map_page(h2, 0u, 0u) == EMS_ERR_HARDWARE);
    mock_fail = 0;

    /* --- no backend -> status reports hardware error --- */
    ems_backend_set(0, 0u, 0u);
    check("no backend -> status HARDWARE", ems_status() == EMS_ERR_HARDWARE);

    printf("\n--------------------------------------------\n");
    printf("EMS host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
