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
 * Build (DOS): wmake boardmap.exe   (needs __WATCOMC__ for the far call)
 *============================================================================*/

#include <stdio.h>
#include <string.h>
#include <dos.h>          /* MK_FP */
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

int main(int argc, char **argv)
{
    const board_descriptor_t *bd = &board_lotech_2mb;
    const char *which = (argc > 1) ? argv[1] : "lotech";

    printf("boardmap - live board EMS bank-switch verify\n");
    printf("--------------------------------------------\n");

    if      (!strcmp(which, "aboveboard")) bd = &board_above_board_plus;
    else if (!strcmp(which, "ems5150"))    bd = &board_ems5150t;
    else if (!strcmp(which, "ast"))        bd = &board_ast_rampage286;
    else                                   bd = &board_lotech_2mb;

    return test_board(bd) ? 0 : 1;
}
