/*============================================================================
 * test_ems_move.c - host test: EMS 4.0 Move/Exchange Memory Region (57h)
 *
 * Drives ems_move() against the simulated conventional + page-frame space
 * (ems_conv.c host arm). Verifies data integrity for every operand combination
 * (conv<->ems, ems<->ems, page-spanning, exchange), that the caller's window
 * map is preserved across a move, and the LIM 4.0 error/overlap status codes.
 *
 * Build: cc -std=c89 -o t ems_core.c ems_move.c ems_conv.c test_ems_move.c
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

static unsigned char mock_map(unsigned int board, unsigned char window)
{
    (void)board; (void)window; return EMS_OK;
}

/* deterministic byte pattern */
static unsigned char pat(unsigned int i) { return (unsigned char)(0x40u + (i % 60u)); }

static void fill_conv(unsigned int seg, unsigned int off, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++) {
        unsigned char b = pat(i);
        ems_conv_write(seg, off + i, &b, 1u);
    }
}

static int conv_matches(unsigned int seg, unsigned int off, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++) {
        unsigned char b;
        ems_conv_read(seg, off + i, &b, 1u);
        if (b != pat(i)) return 0;
    }
    return 1;
}

/* build a move request */
static ems_move_t mk(unsigned long len,
                     unsigned char st, unsigned int sh, unsigned int so, unsigned int sp,
                     unsigned char dt, unsigned int dh, unsigned int dof, unsigned int dp)
{
    ems_move_t m;
    m.length = len;
    m.src_type = st; m.src_handle = sh; m.src_offset = so; m.src_page_seg = sp;
    m.dst_type = dt; m.dst_handle = dh; m.dst_offset = dof; m.dst_page_seg = dp;
    return m;
}

#define CONV EMS_MEM_CONVENTIONAL
#define EXP  EMS_MEM_EXPANDED

int main(void)
{
    ems_move_t m;
    unsigned int h, h2;

    printf("=== EMS 4.0 Move/Exchange (57h) host ===\n\n");

    ems_backend_set(mock_map, 16u, 0xE000u);   /* frame E000, 16 board pages */
    ems_init();
    ems_conv_host_reset();

    check("alloc h (4 pages)",  ems_alloc(4u, &h)  == EMS_OK);
    check("alloc h2 (4 pages)", ems_alloc(4u, &h2) == EMS_OK);

    /* --- conv -> ems -> conv round trip (within one page) --- */
    fill_conv(0x1000u, 0u, 100u);
    m = mk(100u, CONV, 0u, 0u, 0x1000u,  EXP, h, 0u, 0u);
    check("conv->ems ok", ems_move(&m, 0) == EMS_OK);
    m = mk(100u, EXP, h, 0u, 0u,  CONV, 0u, 0u, 0x2000u);
    check("ems->conv ok", ems_move(&m, 0) == EMS_OK);
    check("round-trip data intact", conv_matches(0x2000u, 0u, 100u));

    /* --- page-spanning move (crosses logical page 0->1) --- */
    ems_conv_host_reset();
    fill_conv(0x1000u, 0u, 200u);
    m = mk(200u, CONV, 0u, 0u, 0x1000u,  EXP, h, EMS_PAGE_SIZE - 80u, 0u);
    check("conv->ems spanning ok", ems_move(&m, 0) == EMS_OK);
    m = mk(200u, EXP, h, EMS_PAGE_SIZE - 80u, 0u,  CONV, 0u, 0u, 0x3000u);
    check("ems->conv spanning ok", ems_move(&m, 0) == EMS_OK);
    check("spanning data intact", conv_matches(0x3000u, 0u, 200u));

    /* --- ems -> ems (same handle, non-overlapping pages) --- */
    ems_conv_host_reset();
    fill_conv(0x1000u, 0u, 100u);
    m = mk(100u, CONV, 0u, 0u, 0x1000u,  EXP, h, 0u, 0u);   /* seed page 0 */
    (void)ems_move(&m, 0);
    m = mk(100u, EXP, h, 0u, 0u,  EXP, h, 0u, 2u);          /* page0 -> page2 */
    check("ems->ems ok", ems_move(&m, 0) == EMS_OK);
    m = mk(100u, EXP, h, 0u, 2u,  CONV, 0u, 0u, 0x4000u);   /* page2 -> conv */
    (void)ems_move(&m, 0);
    check("ems->ems data intact", conv_matches(0x4000u, 0u, 100u));

    /* --- exchange conv <-> ems --- */
    ems_conv_host_reset();
    fill_conv(0x1000u, 0u, 64u);                            /* A in conv */
    m = mk(64u, CONV, 0u, 0u, 0x1000u,  EXP, h2, 0u, 0u);
    (void)ems_move(&m, 0);                                  /* ems page0(h2) = A */
    fill_conv(0x1000u, 0u, 64u);                            /* reset conv = A   */
    /* put B into conv: B(i) = pat(i)^0xFF via direct writes */
    {
        unsigned int i;
        for (i = 0; i < 64u; i++) {
            unsigned char b = (unsigned char)(pat(i) ^ 0xFFu);
            ems_conv_write(0x5000u, i, &b, 1u);
        }
    }
    m = mk(64u, CONV, 0u, 0u, 0x5000u,  EXP, h2, 0u, 0u);   /* exchange B(conv) <-> A(ems) */
    check("exchange ok", ems_move(&m, 1) == EMS_OK);
    /* now conv@5000 should hold A (pat), ems h2 page0 should hold B */
    check("exchange: conv got A", conv_matches(0x5000u, 0u, 64u));
    m = mk(64u, EXP, h2, 0u, 0u,  CONV, 0u, 0u, 0x6000u);
    (void)ems_move(&m, 0);
    {
        unsigned int i; int ok = 1;
        for (i = 0; i < 64u; i++) {
            unsigned char b;
            ems_conv_read(0x6000u, i, &b, 1u);
            if (b != (unsigned char)(pat(i) ^ 0xFFu)) { ok = 0; break; }
        }
        check("exchange: ems got B", ok);
    }

    /* --- caller's window map is preserved across a move --- */
    ems_init();
    ems_conv_host_reset();
    (void)ems_alloc(4u, &h);
    check("pre-map h L3 -> window 2", ems_map_page(h, 3u, 2u) == EMS_OK);
    m = mk(50u, CONV, 0u, 0u, 0x1000u,  EXP, h, 0u, 0u);    /* uses windows 0/1 */
    (void)ems_move(&m, 0);
    check("window 2 still holds page 3", ems_window_board_page(2u) == 3u);
    check("window 0 restored to unmapped", ems_window_board_page(0u) == EMS_NIL);

    /* --- error / overlap status codes --- */
    m = mk(100u, 0x02u, 0u, 0u, 0x1000u,  EXP, h, 0u, 0u);
    check("bad src type -> MEM_TYPE(98h)", ems_move(&m, 0) == EMS_ERR_MEM_TYPE);

    m = mk(100u, EXP, 99u, 0u, 0u,  CONV, 0u, 0u, 0x1000u);
    check("bad handle -> INVALID(83h)", ems_move(&m, 0) == EMS_ERR_INVALID_HANDLE);

    m = mk(100u, EXP, h, EMS_PAGE_SIZE, 0u,  CONV, 0u, 0u, 0x1000u);
    check("offset >= page -> OFFSET_RANGE(95h)", ems_move(&m, 0) == EMS_ERR_OFFSET_RANGE);

    m = mk(0x100001UL, CONV, 0u, 0u, 0x1000u,  CONV, 0u, 0u, 0x2000u);
    check("length > 1MB -> LEN_TOO_LONG(96h)", ems_move(&m, 0) == EMS_ERR_LEN_TOO_LONG);

    m = mk(70000UL, EXP, h, 0u, 0u,  CONV, 0u, 0u, 0x1000u);  /* 4 pages = 64KB */
    check("length exceeds alloc -> LEN_EXCEEDS(93h)", ems_move(&m, 0) == EMS_ERR_LEN_EXCEEDS);

    m = mk(100u, EXP, h, 0u, 0u,  EXP, h, 50u, 0u);          /* same handle, overlap */
    check("exchange overlap -> EXCH_OVERLAP(97h)", ems_move(&m, 1) == EMS_ERR_EXCH_OVERLAP);
    {
        /* Verify overlapping move with dst > src preserves EVERY byte (reverse copy!),
         * both intra-page and crossing a 16 KB page boundary. */
        unsigned char orig[600], got[600];
        unsigned int i;
        int ok = 1;
        for (i = 0; i < 600; i++) orig[i] = (unsigned char)((i * 7u + 0x13u) & 0xFFu);
        /* Seed handle h at page 0 offset 16000 (crosses 16384 into page 1!) */
        ems_conv_write(0x2000u, 0u, orig, 600u);
        m = mk(600u, CONV, 0u, 0u, 0x2000u,  EXP, h, 16000u, 0u);
        check("seed cross-page overlap src -> OK", ems_move(&m, 0) == EMS_OK);

        /* Overlap dst > src by +200 bytes across the 16 KB boundary */
        m = mk(600u, EXP, h, 16000u, 0u,  EXP, h, 16200u, 0u);
        check("cross-page overlap dst>src -> MOVE_OVERLAP(92h)", ems_move(&m, 0) == EMS_ERR_MOVE_OVERLAP);

        /* Read back [16200..16800) and verify byte-for-byte equality with orig[] */
        m = mk(600u, EXP, h, 16200u, 0u,  CONV, 0u, 0u, 0x3000u);
        check("read back overlapped dst -> OK", ems_move(&m, 0) == EMS_OK);
        ems_conv_read(0x3000u, 0u, got, 600u);
        for (i = 0; i < 600; i++) if (got[i] != orig[i]) { ok = 0; break; }
        check("cross-page overlap dst>src preserved every byte", ok);
    }

    /* LIM 4.0 0x94: conventional operand inside EMS page frame vs expanded -> 0x94 */
    m = mk(64u, CONV, 0u, 0u, 0xE000u,  EXP, h, 0u, 0u);
    check("conv inside EMS frame vs exp -> CONV_EMS_OVL(94h)",
          ems_move(&m, 0) == EMS_ERR_CONV_EMS_OVL);

    /* LIM 4.0 0xA2: conventional operand wrapping past 1 MB -> 0xA2 */
    m = mk(64u, CONV, 0u, 0x0000u, 0xFFFFu,  CONV, 0u, 0u, 0x1000u);
    check("conv wraps 1 MB -> WRAP_1MB(A2h)", ems_move(&m, 0) == EMS_ERR_WRAP_1MB);

    printf("\n--------------------------------------------\n");
    printf("EMS move/exchange tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
