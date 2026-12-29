/*============================================================================
 * test_ems_board.c - host test: EMS manager backend over the board JIT
 *
 * Drives the full manager -> backend -> JIT path on the host and proves the
 * backend emits the EXACT board-specific bank-switch primitive the golden
 * emitter (bd_synthesize_map) would, for the three tier-0 board families the
 * EMS design scopes: AST RAMpage (absolute-window), Lo-tech (consecutive port),
 * Intel Above Board Plus 8 (high-offset port). No hardware: the emitted bytes
 * are byte-compared, never executed.
 *
 * Build: cc -std=c89 -o t ems_core.c ems_board.c board.c jit.c test_ems_board.c
 *============================================================================*/

#include <stdio.h>
#include <string.h>
#include "ems.h"
#include "ems_board.h"
#include "board.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

/* Assert the backend's last-emitted primitive == bd_synthesize_map(bd, native_window, page). */
static void check_emits(const char *what, const board_descriptor_t *bd,
                        unsigned int native_window, unsigned int page)
{
    unsigned char expect[64];
    const unsigned char *got;
    unsigned int glen = 0;
    unsigned int elen;

    elen = (unsigned int)bd_synthesize_map(bd, expect, (unsigned char)native_window, page);
    got  = ems_board_last(&glen);
    check(what, elen != 0 && glen == elen && memcmp(got, expect, elen) == 0);
}

/* Fast-path equivalence: when the emitter produces a pure single-OUT primitive
 * (PUSHF CLI MOV DX,imm16 MOV AL,imm8 OUT POPF RET = 10 bytes), bd_map_io must
 * be eligible and return the SAME (port, value) the emitter encodes; for any
 * other layout (AST, consecutive+commit) bd_map_io must decline. This is what
 * lets ems_board_map's direct-outp fast path stand in for the JIT. */
static void check_fastpath(const char *what, const board_descriptor_t *bd,
                           unsigned int window, unsigned int page)
{
    unsigned char buf[64];
    unsigned int  elen, port = 0, val = 0;
    int           elig;

    elen = (unsigned int)bd_synthesize_map(bd, buf, (unsigned char)window, page);
    elig = bd_map_io(bd, (unsigned char)window, page, &port, &val);

    if (elen == 10u && buf[0] == 0x9Cu && buf[1] == 0xFAu && buf[2] == 0xBAu &&
        buf[5] == 0xB0u && buf[7] == 0xEEu) {
        unsigned int eport = (unsigned int)(buf[3] | (buf[4] << 8));
        unsigned int eval  = buf[6];
        check(what, elig == 1 && port == eport && val == eval);
    } else {
        check(what, elig == 0);   /* needs the full emitter -> must decline */
    }
}

/* Assert the backend's last-emitted primitive == bd_synthesize_unmap(bd, native).
 * Proves the manager actually drove the board to disable the window (the fix for
 * the unmap / restore-of-NIL divergence) and emitted the unmap_value write. */
static void check_emits_unmap(const char *what, const board_descriptor_t *bd,
                              unsigned int native_window)
{
    unsigned char expect[64];
    const unsigned char *got;
    unsigned int glen = 0, elen;

    elen = (unsigned int)bd_synthesize_unmap(bd, expect, (unsigned char)native_window);
    got  = ems_board_last(&glen);
    check(what, elen != 0 && glen == elen && memcmp(got, expect, elen) == 0);
}

/* Fast-path unmap equivalence: when the unmap emitter is a single OUT of
 * unmap_value (10 bytes), bd_unmap_io must be eligible and return the SAME
 * (port, unmap_value); otherwise it must decline. Mirrors check_fastpath. */
static void check_unmap_fastpath(const char *what, const board_descriptor_t *bd,
                                 unsigned int window)
{
    unsigned char buf[64];
    unsigned int  elen, port = 0, val = 0;
    int           elig;

    elen = (unsigned int)bd_synthesize_unmap(bd, buf, (unsigned char)window);
    elig = bd_unmap_io(bd, (unsigned char)window, &port, &val);

    if (elen == 10u && buf[0] == 0x9Cu && buf[1] == 0xFAu && buf[2] == 0xBAu &&
        buf[5] == 0xB0u && buf[7] == 0xEEu) {
        unsigned int eport = (unsigned int)(buf[3] | (buf[4] << 8));
        unsigned int eval  = buf[6];
        check(what, elig == 1 && port == eport && val == eval);
    } else {
        check(what, elig == 0);   /* needs the full emitter -> must decline */
    }
}

/* Kingston/82C631 (KTM-16AT) emitter: the base+2/+3/+4 map + unmap primitives
 * disassembled from KTCEMM.SYS. Verified by exact byte encoding (the board is
 * BUS16_ONLY + a 3-OUT protocol, so no single-OUT fast path drives it). */
static void test_kingston_emitter(void)
{
    const board_descriptor_t *bd = &board_kingston_ktm16at;
    unsigned char buf[64];
    size_t n;
    /* base 0x208: base+2=0x020A; window 2; page 0x123 -> lo 0x23, hi 0x01 (bits 9:8) */
    static const unsigned char want[] = {
        0x9C, 0xFA,                         /* PUSHF; CLI                            */
        0xBA, 0x0A, 0x02, 0xB0, 0x02, 0xEE, /* MOV DX,020A; MOV AL,02; OUT (map sel) */
        0x42,             0xB0, 0x23, 0xEE, /* INC DX(020B); MOV AL,23; OUT (pg lo)  */
        0x42,             0xB0, 0x01, 0xEE, /* INC DX(020C); MOV AL,01; OUT (pg hi)  */
        0x9D, 0xC3                          /* POPF; RET                             */
    };
    /* unmap window 2 = select 0x020A<-2, then physical page 0x3FF (lo 0xFF, hi 0x03) */
    static const unsigned char want_un[] = {
        0x9C, 0xFA,
        0xBA, 0x0A, 0x02, 0xB0, 0x02, 0xEE, /* select map register 2                 */
        0x42,             0xB0, 0xFF, 0xEE, /* base+3 <- 0xFF (page 0x3FF low)        */
        0x42,             0xB0, 0x03, 0xEE, /* base+4 <- 0x03 (page 0x3FF high)       */
        0x9D, 0xC3
    };
    unsigned int port, val;

    printf("\n[Kingston KTM-16AT / 82C631 emitter (map + unmap, RE'd)]\n");
    n = bd_synthesize_map(bd, buf, 2u, 0x123u);
    check("kingston: map(W2,P0x123) is 18 bytes", n == sizeof want);
    check("kingston: map emits base+2 sel / base+3 lo / base+4 hi (exact)",
          n == sizeof want && memcmp(buf, want, sizeof want) == 0);

    check("kingston: window >= window_count declines", bd_synthesize_map(bd, buf, 4u, 0u) == 0);
    check("kingston: page > max_page(1023) declines",  bd_synthesize_map(bd, buf, 0u, 1024u) == 0);
    check("kingston: top window/page (W3,P1023) ok",   bd_synthesize_map(bd, buf, 3u, 1023u) != 0);

    n = bd_synthesize_unmap(bd, buf, 2u);
    check("kingston: unmap(W2) emits page 0x3FF sentinel (exact)",
          n == sizeof want_un && memcmp(buf, want_un, sizeof want_un) == 0);

    check("kingston: bd_map_io declines (multi-OUT -> full emitter)",
          bd_map_io(bd, 0u, 0u, &port, &val) == 0);

    check("kingston: seg E000 -> window 0", bd_window_for_seg(bd, 0xE000u) == 0);
    check("kingston: seg E400 -> window 1", bd_window_for_seg(bd, 0xE400u) == 1);
}

int main(void)
{
    unsigned int total, avail, h, pages;

    printf("=== EMS backend over the board JIT (host) ===\n\n");

    /*------------------------------------------------------------------*
     * Lo-tech 2MB EMS: consecutive ports, frame E000, 4 windows, base 0x260
     *------------------------------------------------------------------*/
    ems_board_install(&board_lotech_2mb, 0xE000u, 1000u);   /* over-large -> capped */
    ems_init();
    check("lotech: total capped to 128 pages",
          ems_page_count(&total, &avail) == EMS_OK && total == 128u && avail == 128u);

    check("lotech: alloc 4 -> handle 1", ems_alloc(4u, &h) == EMS_OK && h == 1u);
    check("lotech: handle owns 4 pages", ems_handle_pages(h, &pages) == EMS_OK && pages == 4u);

    /* logical 0 (board page 0) -> window 0  => native window 0, page 0 */
    check("lotech: map L0->W0 ok", ems_map_page(h, 0u, 0u) == EMS_OK);
    check_emits("lotech: emits consecutive(W0,P0)", &board_lotech_2mb, 0u, 0u);
    /* logical 3 (board page 3) -> window 2  => native window 2, page 3 */
    check("lotech: map L3->W2 ok", ems_map_page(h, 3u, 2u) == EMS_OK);
    check_emits("lotech: emits consecutive(W2,P3)", &board_lotech_2mb, 2u, 3u);

    /*------------------------------------------------------------------*
     * AST RAMpage 286: absolute-window (seg>>10), frame E000 -> base win 56
     *------------------------------------------------------------------*/
    ems_board_install(&board_ast_rampage286, 0xE000u, 512u);
    ems_init();
    check("AST: base window 56 (E000>>10)",
          ems_page_count(&total, &avail) == EMS_OK && total == 512u);
    check("AST: alloc 8 -> handle 1", ems_alloc(8u, &h) == EMS_OK && h == 1u);

    /* logical 0 -> window 0 => native window 56, page 0 */
    check("AST: map L0->W0 ok", ems_map_page(h, 0u, 0u) == EMS_OK);
    check_emits("AST: emits rampage(W56,P0)", &board_ast_rampage286, 56u, 0u);
    /* logical 5 -> window 3 => native window 59, page 5 */
    check("AST: map L5->W3 ok", ems_map_page(h, 5u, 3u) == EMS_OK);
    check_emits("AST: emits rampage(W59,P5)", &board_ast_rampage286, 59u, 5u);

    /*------------------------------------------------------------------*
     * Intel Above Board Plus 8: high-offset port, frame C000 -> base win 0
     *------------------------------------------------------------------*/
    ems_board_install(&board_above_board_plus8, 0xC000u, 128u);
    ems_init();
    check("Plus8: total 128 pages",
          ems_page_count(&total, &avail) == EMS_OK && total == 128u);
    check("Plus8: alloc 4 -> handle 1", ems_alloc(4u, &h) == EMS_OK && h == 1u);

    /* logical 2 (board page 2) -> window 2 => native window 2, page 2 */
    check("Plus8: map L2->W2 ok", ems_map_page(h, 2u, 2u) == EMS_OK);
    check_emits("Plus8: emits high-offset(W2,P2)", &board_above_board_plus8, 2u, 2u);

    /*------------------------------------------------------------------*
     * BocaRAM/AT: 16-bit AT sibling of BocaRAM/XT, same high-offset model
     *------------------------------------------------------------------*/
    ems_board_install(&board_boca_ramat, 0xD000u, 128u);
    ems_init();
    check("BocaAT: total 128 pages",
          ems_page_count(&total, &avail) == EMS_OK && total == 128u);
    check("BocaAT: alloc 4 -> handle 1", ems_alloc(4u, &h) == EMS_OK && h == 1u);
    check("BocaAT: map L2->W2 ok", ems_map_page(h, 2u, 2u) == EMS_OK);
    check_emits("BocaAT: emits high-offset(W2,P2)", &board_boca_ramat, 2u, 2u);

    /*------------------------------------------------------------------*
     * no board bound -> backend reports hardware error
     *------------------------------------------------------------------*/
    ems_board_install(0, 0u, 0u);
    ems_init();
    check("no board: status HARDWARE", ems_status() == EMS_ERR_HARDWARE);

    /*------------------------------------------------------------------*
     * direct-outp fast path: bd_map_io must match the emitter for the
     * single-OUT families, and decline the ones that need the full JIT.
     *------------------------------------------------------------------*/
    check_fastpath("fast: lotech consecutive(W0,P0) == emitter",  &board_lotech_2mb,      0u, 0u);
    check_fastpath("fast: lotech consecutive(W3,P127) == emitter", &board_lotech_2mb,     3u, 127u);
    check_fastpath("fast: picomem consecutive(W1,P200) == emitter",&board_picomem_ems,    1u, 200u);
    check_fastpath("fast: ems5150 high-offset(W0,P0) == emitter",  &board_ems5150t,       0u, 0u);
    check_fastpath("fast: ems5150 high-offset(W3,P127) == emitter",&board_ems5150t,       3u, 127u);
    check_fastpath("fast: plus8 high-offset(W2,P2) == emitter",    &board_above_board_plus8, 2u, 2u);
    check_fastpath("fast: bocaat high-offset(W2,P2) == emitter",   &board_boca_ramat,     2u, 2u);
    check_fastpath("fast: AST declines (needs full emitter)",      &board_ast_rampage286, 0u, 0u);
    /* out-of-range window/page -> decline (matches emitter returning 0) */
    check_fastpath("fast: lotech W4 out-of-range declines",        &board_lotech_2mb,     4u, 0u);
    check_fastpath("fast: ems5150 P128 out-of-range declines",     &board_ems5150t,       0u, 128u);

    /*------------------------------------------------------------------*
     * unmap drives the board (was a manager/hardware divergence). Unmap is a
     * 4.0 API (50h) plus the restore paths (48h/4Eh/57h); each must emit the
     * descriptor's unmap_value, not just poke g_window. 44h stays a pure 3.2
     * map -- logical 0FFFFh is an out-of-range logical page, NOT an unmap (that
     * would leak 4.0 unmap through a 3.2 function exposed in lean mode).
     *------------------------------------------------------------------*/
    ems_board_install(&board_lotech_2mb, 0xE000u, 1000u);   /* base window 0 */
    ems_init();
    ems_alloc(4u, &h);
    check("lotech: map L0->W0 (setup)", ems_map_page(h, 0u, 0u) == EMS_OK);
    /* LIM 4.0 fn 44h unmaps on BX=0FFFFh when g_ems_level == 4.0; lean 3.2 rejects it. */
    g_ems_level = EMS_VERSION_32;
    check("lotech: lean-3.2 44h logical 0FFFFh -> LOG_RANGE",
          ems_map_page(h, EMS_PAGE_UNMAP, 0u) == EMS_ERR_LOG_RANGE);
    g_ems_level = EMS_VERSION_BCD;
    check("lotech: 4.0 44h logical 0FFFFh -> unmaps window 0",
          ems_map_page(h, EMS_PAGE_UNMAP, 0u) == EMS_OK);
    check("  re-map window 0 for 50h test", ems_map_page(h, 0u, 0u) == EMS_OK);

    {
        unsigned int pr[2];
        pr[0] = EMS_PAGE_UNMAP; pr[1] = 2u;                 /* 50h: unmap window 2 */
        check("lotech: 50h unmap W2 ok", ems_map_multi(h, 1u, pr, 0) == EMS_OK);
        check_emits_unmap("lotech: 50h unmap emits OUT unmap_value(W2)", &board_lotech_2mb, 2u);
    }

    {   /* restore an all-unmapped snapshot over a fully-mapped frame: every
         * window must be physically disabled (last emitted primitive = W3). */
        unsigned int snap[EMS_PHYS_PAGES], w2;
        for (w2 = 0; w2 < EMS_PHYS_PAGES; w2++) {
            ems_map_page(h, w2, (unsigned char) w2);        /* map W0..W3 */
            snap[w2] = EMS_NIL;                             /* snapshot: all unmapped */
        }
        check("lotech: phys_restore(all-NIL) ok", ems_phys_restore(snap) == EMS_OK);
        check_emits_unmap("lotech: restore-of-NIL disables the window", &board_lotech_2mb, 3u);
    }

    /* high-offset board: 50h unmap clears the enable bit (unmap_value 0x00) */
    ems_board_install(&board_ems5150t, 0xD000u, 128u);      /* base window 0 */
    ems_init();
    ems_alloc(4u, &h);
    {
        unsigned int pr[2];
        pr[0] = EMS_PAGE_UNMAP; pr[1] = 0u;                 /* 50h: unmap window 0 */
        check("ems5150: 50h unmap W0 ok", ems_map_multi(h, 1u, pr, 0) == EMS_OK);
        check_emits_unmap("ems5150: 50h unmap emits OUT 0x00(W0)", &board_ems5150t, 0u);
    }

    /* direct-outp fast path for unmap: bd_unmap_io == bd_synthesize_unmap, or decline */
    check_unmap_fastpath("fast-unmap: lotech consecutive(W0)",  &board_lotech_2mb,      0u);
    check_unmap_fastpath("fast-unmap: ems5150 high-offset(W0)", &board_ems5150t,        0u);
    check_unmap_fastpath("fast-unmap: ems5150 high-offset(W3)", &board_ems5150t,        3u);
    check_unmap_fastpath("fast-unmap: AST declines",            &board_ast_rampage286,  0u);
    check_unmap_fastpath("fast-unmap: lotech W4 out-of-range",  &board_lotech_2mb,      4u);

    test_kingston_emitter();

    printf("\n--------------------------------------------\n");
    printf("EMS board-JIT backend tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
