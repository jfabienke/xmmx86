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
#include <string.h>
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

/* full register block (for the ES:DI / DS:SI buffer functions) */
static ems_regs_t callf(unsigned char ah, unsigned int al, unsigned int bx, unsigned int dx,
                        unsigned int ds, unsigned int si, unsigned int es, unsigned int di)
{
    ems_regs_t r;
    r.ax = (unsigned int)(((unsigned int)ah << 8) | (al & 0x00FFu));
    r.bx = bx; r.cx = 0; r.dx = dx;
    r.si = si; r.di = di; r.ds = ds; r.es = es;
    ems_dispatch(&r);
    return r;
}

/* write one byte / word into the conv sim (building client buffers) */
static void sb(unsigned int seg, unsigned int off, unsigned int v)
{
    unsigned char b = (unsigned char)v;
    ems_conv_write(seg, off, &b, 1u);
}
static void sw(unsigned int seg, unsigned int off, unsigned int v)
{
    unsigned char w[2];
    w[0] = (unsigned char)(v & 0xFFu); w[1] = (unsigned char)((v >> 8) & 0xFFu);
    ems_conv_write(seg, off, w, 2u);
}
static unsigned int rdw(unsigned int seg, unsigned int off)
{
    unsigned char w[2];
    ems_conv_read(seg, off, w, 2u);
    return (unsigned int)(w[0] | (w[1] << 8));
}

/* 50h needs CX=count, which callf does not set */
static ems_regs_t call50(unsigned int al, unsigned int cx, unsigned int dx,
                         unsigned int ds, unsigned int si)
{
    ems_regs_t r;
    r.ax = (unsigned int)(((unsigned int)EMS_FN_MAP_MULTI << 8) | (al & 0x00FFu));
    r.bx = 0; r.cx = cx; r.dx = dx; r.si = si; r.di = 0; r.ds = ds; r.es = 0;
    ems_dispatch(&r);
    return r;
}

int main(void)
{
    ems_regs_t r;
    unsigned int handle;

    printf("=== INT 67h register marshalling (host) ===\n\n");

    /* 8 board pages (128 KB), page frame at E000:0000 */
    ems_backend_set(mock_map, 8u, 0xE000u);
    ems_init();

    /* --- 46h version: AL=0x40, AH=0 --- */
    r = call(EMS_FN_VERSION, 0, 0, 0);
    check("46h version -> AL=0x40, AH=OK", AL(r) == 0x40u && AH(r) == EMS_OK);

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

    /* ===== EMS 4.0 dispatcher surface (4Dh fill, 53h, 54h, 57h) ===== */
    ems_init();
    ems_conv_host_reset();
    {
        unsigned int ha, hb;
        char nbuf[EMS_HANDLE_NAME_LEN];

        r = call(EMS_FN_ALLOC, 0, 3u, 0); ha = r.dx;
        r = call(EMS_FN_ALLOC, 0, 2u, 0); hb = r.dx;

        /* 53h/01 set name: DX=handle, DS:SI -> "WORKAREA" at 3000:0 */
        ems_conv_write(0x3000u, 0u, "WORKAREA", EMS_HANDLE_NAME_LEN);
        r = callf(EMS_FN_HANDLE_NAME, EMS_SUB_NAME_SET, 0, ha, 0x3000u, 0u, 0, 0);
        check("53h set name -> OK", AH(r) == EMS_OK);

        /* 53h/00 get name: DX=handle -> ES:DI at 3100:0 */
        r = callf(EMS_FN_HANDLE_NAME, EMS_SUB_NAME_GET, 0, ha, 0, 0, 0x3100u, 0);
        ems_conv_read(0x3100u, 0u, nbuf, EMS_HANDLE_NAME_LEN);
        check("53h get name round-trips", AH(r) == EMS_OK && memcmp(nbuf, "WORKAREA", 8) == 0);

        /* 53h set duplicate -> NAME_EXISTS */
        r = callf(EMS_FN_HANDLE_NAME, EMS_SUB_NAME_SET, 0, hb, 0x3000u, 0u, 0, 0);
        check("53h set dup -> NAME_EXISTS", AH(r) == EMS_ERR_NAME_EXISTS);

        /* 53h bad subfunction -> SUBFUNCTION */
        r = callf(EMS_FN_HANDLE_NAME, 0x05u, 0, ha, 0, 0, 0, 0);
        check("53h bad subfn -> SUBFUNCTION", AH(r) == EMS_ERR_SUBFUNCTION);

        /* 54h/01 search "WORKAREA" -> DX = ha */
        ems_conv_write(0x3200u, 0u, "WORKAREA", EMS_HANDLE_NAME_LEN);
        r = callf(EMS_FN_HANDLE_DIR, EMS_SUB_DIR_SEARCH, 0, 0, 0x3200u, 0u, 0, 0);
        check("54h search -> DX=ha", AH(r) == EMS_OK && r.dx == ha);

        /* 54h/01 search missing -> NAME_NOT_FOUND */
        ems_conv_write(0x3200u, 0u, "MISSING ", EMS_HANDLE_NAME_LEN);
        r = callf(EMS_FN_HANDLE_DIR, EMS_SUB_DIR_SEARCH, 0, 0, 0x3200u, 0u, 0, 0);
        check("54h search missing -> NOT_FOUND", AH(r) == EMS_ERR_NAME_NOT_FOUND);

        /* 54h/02 total handles -> BX */
        r = callf(EMS_FN_HANDLE_DIR, EMS_SUB_DIR_COUNT, 0, 0, 0, 0, 0, 0);
        check("54h count -> BX=MAX-1", AH(r) == EMS_OK && r.bx == EMS_MAX_HANDLES - 1u);

        /* 54h/00 get-all: ES:DI <- entries at 3300:0, AL=count(2) */
        r = callf(EMS_FN_HANDLE_DIR, EMS_SUB_DIR_GET_ALL, 0, 0, 0, 0, 0x3300u, 0);
        check("54h dir -> AL=2 entries", AH(r) == EMS_OK && AL(r) == 2u);
        {
            unsigned char w[2];
            ems_conv_read(0x3300u, 0u, w, 2u);        /* entry 0 handle */
            check("54h dir entry0 handle == ha", (unsigned int)(w[0] | (w[1] << 8)) == ha);
            ems_conv_read(0x3300u, 2u, nbuf, EMS_HANDLE_NAME_LEN);
            check("54h dir entry0 name == WORKAREA", memcmp(nbuf, "WORKAREA", 8) == 0);
        }

        /* 4Dh: ES:DI <- {handle,pages} pairs at 3400:0, BX=count(2) */
        r = callf(EMS_FN_ALL_PAGES, 0, 0, 0, 0, 0, 0x3400u, 0);
        check("4Dh -> BX=2 entries", AH(r) == EMS_OK && r.bx == 2u);
        {
            unsigned char w[2];
            ems_conv_read(0x3400u, 0u, w, 2u);
            check("4Dh entry0 handle == ha", (unsigned int)(w[0] | (w[1] << 8)) == ha);
            ems_conv_read(0x3400u, 2u, w, 2u);
            check("4Dh entry0 pages == 3", (unsigned int)(w[0] | (w[1] << 8)) == 3u);
        }

        /* 57h/00 conv->conv move via the dispatcher: build the 18-byte request */
        ems_conv_write(0x4000u, 0u, "0123456789ABCDEF", 16u);
        sw(0x3500u, 0u, 16u);  sw(0x3500u, 2u, 0u);    /* length = 16            */
        sb(0x3500u, 4u, EMS_MEM_CONVENTIONAL);          /* src type               */
        sw(0x3500u, 5u, 0u);                            /* src handle             */
        sw(0x3500u, 7u, 0u);                            /* src offset             */
        sw(0x3500u, 9u, 0x4000u);                       /* src segment            */
        sb(0x3500u, 11u, EMS_MEM_CONVENTIONAL);         /* dst type               */
        sw(0x3500u, 12u, 0u);                           /* dst handle             */
        sw(0x3500u, 14u, 0u);                           /* dst offset             */
        sw(0x3500u, 16u, 0x4400u);                      /* dst segment            */
        r = callf(EMS_FN_MOVE_REGION, EMS_SUB_MOVE, 0, 0, 0x3500u, 0u, 0, 0);
        check("57h move -> OK", AH(r) == EMS_OK);
        ems_conv_read(0x4400u, 0u, nbuf, 8u);
        check("57h moved bytes match", memcmp(nbuf, "01234567", 8) == 0);

        /* 57h bad subfunction -> SUBFUNCTION */
        r = callf(EMS_FN_MOVE_REGION, 0x05u, 0, 0, 0x3500u, 0u, 0, 0);
        check("57h bad subfn -> SUBFUNCTION", AH(r) == EMS_ERR_SUBFUNCTION);

        /* ===== 4.0 detection-safe surface: 58h, 50h, 4Eh ===== */

        /* 58h/01 count -> CX = 4 mappable physical pages */
        r = callf(EMS_FN_MAPPABLE, EMS_SUB_MAPARR_COUNT, 0, 0, 0, 0, 0, 0);
        check("58h count -> CX=4", AH(r) == EMS_OK && r.cx == EMS_PHYS_PAGES);

        /* 58h/00 get array -> ES:DI = {segment, page#} entries (frame E000) */
        r = callf(EMS_FN_MAPPABLE, EMS_SUB_MAPARR_GET, 0, 0, 0, 0, 0x3600u, 0);
        check("58h array -> CX=4", AH(r) == EMS_OK && r.cx == EMS_PHYS_PAGES);
        check("58h entry0 = {E000,0}", rdw(0x3600u, 0u) == 0xE000u && rdw(0x3600u, 2u) == 0u);
        check("58h entry1 = {E400,1}", rdw(0x3600u, 4u) == 0xE400u && rdw(0x3600u, 6u) == 1u);
        check("58h entry2 = {E800,2}", rdw(0x3600u, 8u) == 0xE800u && rdw(0x3600u, 10u) == 2u);

        /* 50h/00 map-multiple by page: ha L0->win0, L1->win1 (ha owns board 0,1,2) */
        sw(0x3700u, 0u, 0u); sw(0x3700u, 2u, 0u);
        sw(0x3700u, 4u, 1u); sw(0x3700u, 6u, 1u);
        r = call50(EMS_SUB_MAP_BY_PAGE, 2u, ha, 0x3700u, 0u);
        check("50h by-page -> OK", AH(r) == EMS_OK);
        check("50h win0==board0", ems_window_board_page(0u) == 0u);
        check("50h win1==board1", ems_window_board_page(1u) == 1u);

        /* 50h/01 map-multiple by segment: ha L2 -> window via segment E800 (window 2) */
        sw(0x3700u, 0u, 2u); sw(0x3700u, 2u, 0xE800u);
        r = call50(EMS_SUB_MAP_BY_SEG, 1u, ha, 0x3700u, 0u);
        check("50h by-seg -> OK", AH(r) == EMS_OK);
        check("50h win2==board2", ems_window_board_page(2u) == 2u);

        /* 50h unmap (logical FFFF) */
        sw(0x3700u, 0u, EMS_PAGE_UNMAP); sw(0x3700u, 2u, 0u);
        r = call50(EMS_SUB_MAP_BY_PAGE, 1u, ha, 0x3700u, 0u);
        check("50h unmap win0 -> OK", AH(r) == EMS_OK);
        check("50h win0 unmapped", ems_window_board_page(0u) == EMS_NIL);

        /* 50h count > 4 windows -> PHYS_RANGE */
        r = call50(EMS_SUB_MAP_BY_PAGE, 5u, ha, 0x3700u, 0u);
        check("50h count>4 -> PHYS_RANGE", AH(r) == EMS_ERR_PHYS_RANGE);

        /* 4Eh/03 size -> AL = 8 (four windows x 2 bytes) */
        r = callf(EMS_FN_PAGE_MAP, EMS_SUB_PMAP_SIZE, 0, 0, 0, 0, 0, 0);
        check("4Eh size -> AL=8", AH(r) == EMS_OK && AL(r) == EMS_PHYS_PAGES * 2u);

        /* 4Eh/00 get: map ha L0->win0, snapshot to ES:DI */
        (void)call(EMS_FN_MAP, 0u, 0u, ha);
        r = callf(EMS_FN_PAGE_MAP, EMS_SUB_PMAP_GET, 0, 0, 0, 0, 0x3800u, 0);
        check("4Eh get -> win0 board==0", AH(r) == EMS_OK && rdw(0x3800u, 0u) == 0u);

        /* 4Eh/01 set: window0 <- board 2, others unmapped */
        sw(0x3900u, 0u, 2u); sw(0x3900u, 2u, EMS_NIL);
        sw(0x3900u, 4u, EMS_NIL); sw(0x3900u, 6u, EMS_NIL);
        r = callf(EMS_FN_PAGE_MAP, EMS_SUB_PMAP_SET, 0, 0, 0x3900u, 0u, 0, 0);
        check("4Eh set -> win0 board==2", AH(r) == EMS_OK && ems_window_board_page(0u) == 2u);

        /* 4Eh bad subfunction */
        r = callf(EMS_FN_PAGE_MAP, 0x09u, 0, 0, 0, 0, 0, 0);
        check("4Eh bad subfn -> SUBFUNCTION", AH(r) == EMS_ERR_SUBFUNCTION);

        (void)hb;
    }

    /* ===== lean 3.2 mode: API-level reclaim gate (LTEMM-style) =============
     * In lean mode the six 4.0 handlers (CODE40) are reclaimed at INIT, so the
     * dispatcher refuses them up front with UNDEF_FUNCTION and 46h reports 3.2,
     * while the whole 3.2 surface keeps working. */
    g_ems_level = EMS_VERSION_32;
    {
        unsigned int h;

        r = call(EMS_FN_VERSION, 0, 0, 0);
        check("lean: 46h version -> AL=0x32", AL(r) == EMS_VERSION_32 && AH(r) == EMS_OK);

        r = call(EMS_FN_PAGE_MAP, EMS_SUB_PMAP_SIZE, 0, 0);
        check("lean: 4Eh -> UNDEF_FUNCTION", AH(r) == EMS_ERR_UNDEF_FUNCTION);
        r = call50(EMS_SUB_MAP_BY_PAGE, 0u, 0u, 0u, 0u);
        check("lean: 50h -> UNDEF_FUNCTION", AH(r) == EMS_ERR_UNDEF_FUNCTION);
        r = callf(EMS_FN_HANDLE_NAME, EMS_SUB_NAME_GET, 0, 0, 0, 0, 0, 0);
        check("lean: 53h -> UNDEF_FUNCTION", AH(r) == EMS_ERR_UNDEF_FUNCTION);
        r = callf(EMS_FN_HANDLE_DIR, EMS_SUB_DIR_COUNT, 0, 0, 0, 0, 0, 0);
        check("lean: 54h -> UNDEF_FUNCTION", AH(r) == EMS_ERR_UNDEF_FUNCTION);
        r = callf(EMS_FN_MOVE_REGION, EMS_SUB_MOVE, 0, 0, 0, 0, 0, 0);
        check("lean: 57h -> UNDEF_FUNCTION", AH(r) == EMS_ERR_UNDEF_FUNCTION);
        r = callf(EMS_FN_MAPPABLE, EMS_SUB_MAPARR_COUNT, 0, 0, 0, 0, 0, 0);
        check("lean: 58h -> UNDEF_FUNCTION", AH(r) == EMS_ERR_UNDEF_FUNCTION);

        /* the 3.2 surface stays live in lean mode */
        r = call(EMS_FN_STATUS, 0, 0, 0);
        check("lean: 40h status still OK", AH(r) == EMS_OK);
        r = call(EMS_FN_ALLOC, 0, 2u, 0); h = r.dx;
        check("lean: 43h alloc still OK", AH(r) == EMS_OK);
        r = call(EMS_FN_MAP, 0u, 0u, h);
        check("lean: 44h map still OK", AH(r) == EMS_OK);
        r = call(EMS_FN_SAVE_MAP, 0, 0, h);
        check("lean: 47h save still OK", AH(r) == EMS_OK);
        r = call(EMS_FN_DEALLOC, 0, 0, h);
        check("lean: 45h dealloc with saved map -> 0x86", AH(r) == EMS_ERR_SAVE_MAP);
        r = call(EMS_FN_RESTORE_MAP, 0, 0, h);
        check("lean: 48h restore still OK", AH(r) == EMS_OK);
        r = callf(EMS_FN_ALL_PAGES, 0, 0, 0, 0, 0, 0x3A00u, 0);  /* 4Dh: 3.2, not gated */
        check("lean: 4Dh all-pages still OK", AH(r) == EMS_OK);
        r = call(EMS_FN_DEALLOC, 0, 0, h);
        check("lean: 45h dealloc still OK", AH(r) == EMS_OK);
    }
    g_ems_level = EMS_VERSION_BCD;             /* restore default for any later use */

    printf("\n--------------------------------------------\n");
    printf("EMS dispatcher tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
