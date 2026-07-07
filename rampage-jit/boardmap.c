/*============================================================================
 * boardmap.c - Live board EMS bank-switch validation (DOS / on 86Box)
 *
 * The board-path analogue of umafill: for the board selected on the command
 * line, JIT-emit bd_synthesize_map(), execute it (far-call the buffer), and
 * prove the emitter really drives the card -- map two physical pages to the
 * same window, write distinct patterns, and confirm each page retains its own
 * content across remaps (a working hardware bank switch).
 *
 *   boardmap lotech      (lotechems @ 0x260, frame E000)
 *   boardmap aboveboard  (iab       @ 0x258, frame C000)
 *   boardmap ems5150     (ems5150   @ 0x208, fixed frame D000)
 *   boardmap ast         (rampage   @ 0x218, maps across the UMA)
 *
 * Second arg modes:
 *   count - VERBOSE clone of bd_count_pages' installed-RAM walk (same sigs,
 *           order, anchor re-check), run under A20 off AND on; reports the
 *           break page + rb/sp/a0. Built for the 122-vs-128 diagnosis.
 *   dump  - post-mortem reader for the driver's CACHE_TRACE board-RAM stashes
 *           (D1 A6 break / D1 A7 count at high pages) + page-content peek.
 *   frags - print the frag-synthesized map/unmap primitives as hex without
 *           executing (the on-target twin of test_frag_parity.c's goldens;
 *           see docs/JIT_FRAGMENTS.md).
 *
 * Build (DOS): wmake boardmap.exe   (needs __WATCOMC__ for the far call)
 *============================================================================*/

#include <stdio.h>
#include <string.h>
#include <dos.h>          /* MK_FP */
#include <conio.h>        /* inp/outp (count mode's KBC A20 toggle) */
#include "board.h"

/* Emit a map primitive for (window,page) and execute it on the board:
 * patch the trailing near RET (0xC3) to a far RET (0xCB) and far-call it
 * (the block preserves IF via PUSHF/POPF). Mirrors main.c's HW-exec path. */
static int run_map(const board_descriptor_t *bd, unsigned char window, unsigned int page)
{
    unsigned char buf[64];
    size_t len = bd_synthesize_map(bd, buf, window, page);
    void (__far *fn)(void);

    if (len == 0 || len > sizeof(buf)) return 0;
    buf[len - 1] = 0xCB;                                  /* near RET -> far RET */
    fn = (void (__far *)(void))(void __far *) buf;
    fn();                                                 /* far-call the JIT block */
    return 1;
}

static int test_board(const board_descriptor_t *bd)
{
    unsigned int  target_seg = bd->frame_seg ? bd->frame_seg : 0xE000u; /* AST: E000 (86Box rampage frame) */
    int           window     = bd_window_for_seg(bd, target_seg);
    unsigned int volatile __far *w;
    unsigned int  v0, v1, v0b;

    printf("  board   : %s  (base 0x%04X, bus %u-bit)\n", bd->name, bd->io_base, bd->bus_width);
    if (window < 0) { printf("  no window for seg %04X\n", target_seg); return 0; }
    printf("  window  : %d -> %04X:0000\n", window, target_seg);
    w = (unsigned int volatile __far *) MK_FP(target_seg, 0);

    if (!run_map(bd, (unsigned char) window, 0)) { printf("  emit/exec failed\n"); return 0; }
    *w = 0xAA11u;                                          /* page 0 <- AA11 */
    run_map(bd, (unsigned char) window, 1);
    *w = 0x5522u;                                          /* page 1 <- 5522 */
    run_map(bd, (unsigned char) window, 0);
    v0  = *w;                                              /* page 0: expect AA11 */
    run_map(bd, (unsigned char) window, 1);
    v1  = *w;                                              /* page 1: expect 5522 */
    run_map(bd, (unsigned char) window, 0);
    v0b = *w;                                              /* page 0 again: AA11 */

    printf("  page0=%04X (want AA11)  page1=%04X (want 5522)  page0_again=%04X\n", v0, v1, v0b);
    if (v0 == 0xAA11u && v1 == 0x5522u && v0b == 0xAA11u) {
        printf("  RESULT: PASS - bank switch maps distinct physical pages\n");
        return 1;
    }
    printf("  RESULT: FAIL\n");
    return 0;
}

/* Verbose clone of bd_count_pages (board_detect.c): identical anchor sig
 * (0xA5 at page 0), identical per-page sig 0x40|(p&0x3F), identical
 * write -> readback -> remap-0 -> anchor-recheck order. Differences are
 * diagnostic only: it REPORTS the break page with rb/sp/a0, and it logs the
 * page-63/64 sig-wrap crossing (pages 64..127 reuse the sigs of 0..63). */
static int count_pages_verbose(const board_descriptor_t *bd)
{
    unsigned int  frame = bd->frame_seg ? bd->frame_seg : 0xE000u;
    unsigned char volatile __far *b = (unsigned char volatile __far *) MK_FP(frame, 0);
    unsigned int  p, installed;
    unsigned char s0 = 0xA5, sp, rb, a0;

    printf("  count   : %s  frame %04X  max_page %u\n", bd->name, frame, bd->max_page);

    if (!run_map(bd, 0, 0)) { printf("  emit/exec failed\n"); return 0; }
    *b = s0;
    rb = *b;
    if (rb != s0) { printf("  anchor: page 0 wrote A5 read %02X -> no RAM\n", rb); return 0; }
    installed = 1u;

    for (p = 1u; p <= bd->max_page; p++) {
        sp = (unsigned char)(0x40u | (p & 0x3Fu));
        run_map(bd, 0, p);
        *b = sp;
        rb = *b;
        run_map(bd, 0, 0);
        a0 = *b;
        if (rb != sp || a0 != s0) {
            printf("  BREAK at page %u: wrote %02X read %02X, anchor %02X (want A5)\n",
                   p, sp, rb, a0);
            break;
        }
        installed = p + 1u;
        if (p == 63u || p == 64u || (p & 31u) == 0u)
            printf("  ok through page %u (sig %02X)\n", p, sp);
    }

    printf("  RESULT: %u pages (%u KB)\n", installed, installed * 16u);
    return installed;
}

/* KBC A20 gate toggle (the same D1/DF|DD sequence xms_a20 uses on a 286): the
 * driver's seed-time walk runs inside its A20 bracket, the bare client's does
 * not -- so `count` runs one pass per A20 state to discriminate whether A20 is
 * what makes the driver-context walk stop early. */
static void kbc_wait(void)
{
    unsigned int i;
    for (i = 0; i < 50000u; i++)
        if (!(inp(0x64) & 0x02)) return;
}
static void a20_set_kbc(int on)
{
    kbc_wait(); outp(0x64, 0xD1);
    kbc_wait(); outp(0x60, on ? 0xDF : 0xDD);
    kbc_wait();
}

int main(int argc, char **argv)
{
    const board_descriptor_t *bd = &board_lotech_2mb;
    const char *which = (argc > 1) ? argv[1] : "lotech";

    printf("boardmap - live board EMS bank-switch verify\n");
    printf("--------------------------------------------\n");

    if      (!strcmp(which, "aboveboard")) bd = &board_above_board_plus;
    else if (!strcmp(which, "ems5150"))    bd = &board_ems5150t;
    else if (!strcmp(which, "ev165a"))     bd = &board_everex_ev165a;
    else if (!strcmp(which, "ev159"))      bd = &board_everex_ev159;
    else if (!strcmp(which, "ast"))        bd = &board_ast_rampage286;
    else if (!strcmp(which, "kingston"))   bd = &board_kingston_ktm16at;
    else if (!strcmp(which, "ctneat"))     bd = &board_ct_neat;
    else if (!strcmp(which, "rampagext"))  bd = &board_ast_rampagext;
    else if (!strcmp(which, "bocaxt"))     bd = &board_boca_ramxt;
    else if (!strcmp(which, "bocaat"))     bd = &board_boca_ramat;
    else if (!strcmp(which, "headland"))   bd = &board_headland_ht18;
    else                                   bd = &board_lotech_2mb;

    bd_program_frame(bd);    /* prog_frame boards (EV-159): place the frame first  */
    bd_chipset_enable(bd);   /* chipset_enable boards (C&T 82C631): detect+program+enable */

    if (argc > 2 && !strcmp(argv[2], "frags")) {
        /* On-target twin of the host golden tests (docs/JIT_FRAGMENTS.md):
         * print the frag-synthesized map/unmap primitives for sample pages as
         * hex, without executing anything. Usable on real hardware during a
         * board RE to eyeball what would be emitted. mkfrag.py --dump is the
         * build-time counterpart (templates + slot offsets). */
        unsigned char b[64];
        unsigned int i;
        size_t n;
        n = bd_synthesize_map(bd, b, 0, 0);
        printf("  map w0 p0   (%2u):", (unsigned int) n);
        for (i = 0; i < n; i++) printf(" %02X", b[i]);
        printf("\n");
        n = bd_synthesize_map(bd, b, 1, 63);
        printf("  map w1 p63  (%2u):", (unsigned int) n);
        for (i = 0; i < n; i++) printf(" %02X", b[i]);
        printf("\n");
        n = bd_synthesize_unmap(bd, b, 0);
        printf("  unmap w0    (%2u):", (unsigned int) n);
        for (i = 0; i < n; i++) printf(" %02X", b[i]);
        printf("\n");
        return 0;
    }

    if (argc > 2 && !strcmp(argv[2], "dump")) {
        /* Post-mortem reader for the driver's CACHE_TRACE break stash (see
         * board_detect.c): map interesting pages and print their first bytes.
         * max_page carries D1 A6 <p> <rb> <a0> if the driver walk broke. */
        static const unsigned int pg[] = { 0u, 1u, 121u, 122u, 123u, 126u, 127u };
        unsigned char volatile __far *b =
            (unsigned char volatile __far *) MK_FP(bd->frame_seg ? bd->frame_seg : 0xE000u, 0);
        unsigned int i, j;
        for (i = 0; i < sizeof(pg) / sizeof(pg[0]); i++) {
            if (!run_map(bd, 0, pg[i])) { printf("  emit/exec failed\n"); return 1; }
            printf("  page %3u:", pg[i]);
            for (j = 0; j < 20; j++) printf(" %02X", b[j]);
            printf("\n");
        }
        return 0;
    }

    if (argc > 2 && !strcmp(argv[2], "count")) {
        int n1, n2;
        printf("pass 1: A20 off (client default)\n");
        n1 = count_pages_verbose(bd);
        printf("pass 2: A20 on (driver-seed context)\n");
        a20_set_kbc(1);
        n2 = count_pages_verbose(bd);
        a20_set_kbc(0);
        printf("A20-off: %d pages / A20-on: %d pages\n", n1, n2);
        return (n1 && n2) ? 0 : 1;
    }

    return test_board(bd) ? 0 : 1;
}
