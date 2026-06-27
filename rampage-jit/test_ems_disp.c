/*============================================================================
 * test_ems_disp.c - host test: INT 67h register marshalling (ems_dispatch)
 *
 * Exercises the EMS entry point at the register level: AH selects the function,
 * inputs arrive in AL/BX/DX and results come back in AH (status) + AL/BX/DX, per
 * the LIM calling convention. This is the layer the asm trampoline (ems67.asm)
 * feeds; here we drive it directly with register blocks, no hardware.
 *
 * Build: cc -std=c89 -o t ems_core.c test_ems_disp.c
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

/*--- recording mock backend (mirrors test_ems.c) ---------------------------*/
static unsigned int  mock_board[EMS_PHYS_PAGES];
static int           mock_fail;

static unsigned char mock_map(unsigned int board, unsigned char window)
{
    if (mock_fail) return EMS_ERR_HARDWARE;
    if (window < EMS_PHYS_PAGES) mock_board[window] = board;
    return EMS_OK;
}

/*--- helpers: build a register block and read AH ----------------------------*/
static ems_regs_t call(unsigned char ah, unsigned int al,
                       unsigned int bx, unsigned int dx)
{
    ems_regs_t r;
    r.ax = (unsigned int)(((unsigned int)ah << 8) | (al & 0x00FFu));
    r.bx = bx; r.cx = 0; r.dx = dx;
    r.si = 0;  r.di = 0; r.ds = 0; r.es = 0;
    ems_dispatch(&r);
    return r;
}

#define AH(r)  ((unsigned char)((r).ax >> 8))
#define AL(r)  ((unsigned char)((r).ax & 0x00FFu))

int main(void)
{
    ems_regs_t r;
    unsigned int handle;

    printf("=== INT 67h register marshalling (host) ===\n\n");

    /* 8 board pages (128 KB), page frame at E000:0000 */
    ems_backend_set(mock_map, 8u, 0xE000u);
    ems_init();

    /* --- 46h version: AL=0x32, AH=0 --- */
    r = call(EMS_FN_VERSION, 0, 0, 0);
    check("46h version -> AL=0x32, AH=OK", AL(r) == 0x32u && AH(r) == EMS_OK);

    /* --- 40h status --- */
    r = call(EMS_FN_STATUS, 0, 0, 0);
    check("40h status -> AH=OK", AH(r) == EMS_OK);

    /* --- 41h frame segment -> BX --- */
    r = call(EMS_FN_FRAME_SEG, 0, 0, 0);
    check("41h frame seg -> BX=E000, AH=OK", r.bx == 0xE000u && AH(r) == EMS_OK);

    /* --- 42h page count -> BX=avail, DX=total --- */
    r = call(EMS_FN_PAGE_COUNT, 0, 0, 0);
    check("42h count -> BX=8 avail, DX=8 total", r.bx == 8u && r.dx == 8u && AH(r) == EMS_OK);

    /* --- 43h allocate BX=3 -> DX=handle --- */
    r = call(EMS_FN_ALLOC, 0, 3u, 0);
    check("43h alloc 3 -> DX=handle 1, AH=OK", r.dx == 1u && AH(r) == EMS_OK);
    handle = r.dx;

    r = call(EMS_FN_PAGE_COUNT, 0, 0, 0);
    check("  42h avail now 5", r.bx == 5u && r.dx == 8u);

    /* --- 4Ch pages owned by handle: DX=handle -> BX=pages --- */
    r = call(EMS_FN_HANDLE_PAGES, 0, 0, handle);
    check("4Ch handle pages -> BX=3, AH=OK", r.bx == 3u && AH(r) == EMS_OK);

    /* --- 4Bh handle count -> BX --- */
    r = call(EMS_FN_HANDLE_COUNT, 0, 0, 0);
    check("4Bh handle count -> BX=1, AH=OK", r.bx == 1u && AH(r) == EMS_OK);

    /* --- 44h map: AL=window, BX=logical, DX=handle --- */
    r = call(EMS_FN_MAP, 0u, 0u, handle);              /* window 0, logical 0 */
    check("44h map L0->win0 -> AH=OK", AH(r) == EMS_OK && mock_board[0] == 0u);
    r = call(EMS_FN_MAP, 1u, 2u, handle);              /* window 1, logical 2 */
    check("44h map L2->win1 -> AH=OK", AH(r) == EMS_OK && mock_board[1] == 2u);

    /* logical out of range */
    r = call(EMS_FN_MAP, 0u, 3u, handle);
    check("44h map L3 -> AH=LOG_RANGE", AH(r) == EMS_ERR_LOG_RANGE);
    /* physical window out of range */
    r = call(EMS_FN_MAP, 4u, 0u, handle);
    check("44h map win4 -> AH=PHYS_RANGE", AH(r) == EMS_ERR_PHYS_RANGE);
    /* invalid handle */
    r = call(EMS_FN_MAP, 0u, 0u, 7u);
    check("44h map bad handle -> AH=INVALID", AH(r) == EMS_ERR_INVALID_HANDLE);

    /* --- 47h/48h save + restore by handle --- */
    r = call(EMS_FN_SAVE_MAP, 0, 0, handle);
    check("47h save map -> AH=OK", AH(r) == EMS_OK);
    r = call(EMS_FN_SAVE_MAP, 0, 0, handle);
    check("47h save again -> AH=SAVE_DUP", AH(r) == EMS_ERR_SAVE_DUP);
    r = call(EMS_FN_RESTORE_MAP, 0, 0, handle);
    check("48h restore map -> AH=OK", AH(r) == EMS_OK);

    /* --- 4Dh all-handle pages -> BX=count --- */
    r = call(EMS_FN_ALL_PAGES, 0, 0, 0);
    check("4Dh all pages -> BX=1, AH=OK", r.bx == 1u && AH(r) == EMS_OK);

    /* --- 43h alloc 0 -> ZERO_PAGES via the dispatcher --- */
    r = call(EMS_FN_ALLOC, 0, 0u, 0);
    check("43h alloc 0 -> AH=ZERO_PAGES", AH(r) == EMS_ERR_ZERO_PAGES);

    /* --- 45h deallocate: DX=handle --- */
    r = call(EMS_FN_DEALLOC, 0, 0, handle);
    check("45h dealloc -> AH=OK", AH(r) == EMS_OK);
    r = call(EMS_FN_PAGE_COUNT, 0, 0, 0);
    check("  42h avail back to 8", r.bx == 8u);
    r = call(EMS_FN_DEALLOC, 0, 0, handle);
    check("45h dealloc again -> AH=INVALID", AH(r) == EMS_ERR_INVALID_HANDLE);

    /* --- undefined function code --- */
    r = call(0x60u, 0, 0, 0);
    check("undefined fn 60h -> AH=UNDEF_FUNCTION", AH(r) == EMS_ERR_UNDEF_FUNCTION);

    /* --- hardware fault propagates through the dispatcher --- */
    r = call(EMS_FN_ALLOC, 0, 1u, 0);
    handle = r.dx;
    mock_fail = 1;
    r = call(EMS_FN_MAP, 0u, 0u, handle);
    check("44h map under hw fault -> AH=HARDWARE", AH(r) == EMS_ERR_HARDWARE);
    mock_fail = 0;

    printf("\n--------------------------------------------\n");
    printf("EMS dispatcher tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
