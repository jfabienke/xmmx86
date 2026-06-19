/*============================================================================
 * test_provider.c - Verify the board adapter through the mm_provider seam
 *
 * Closes the loop: drives the AST board *through the provider interface* and
 * confirms map_page / block_set reproduce the byte-exact golden vectors that
 * the raw emitter (main.c) already validated - proving the seam adds no drift.
 * Also runs a Lo-tech descriptor through the same adapter to prove generality.
 *
 * Host: cc -o test_provider mm_provider.c mm_adapt_board.c board.c jit.c test_provider.c
 *============================================================================*/

#include <stdio.h>
#include "mm_provider.h"
#include "board.h"

extern const unsigned char *mm_board_last_code(mm_provider_t *self, unsigned int *len);

static int g_pass = 0, g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { printf("  [PASS] %s\n", what); g_pass++; }
    else      { printf("  [FAIL] %s\n", what); g_fail++; }
}

static int bytes_eq(const unsigned char *a, const unsigned char *b, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}

/* AST map(win 52, page 12), base 0x218, attr 0x00 - the golden vector from main.c */
static const unsigned char WANT_AST[] = {
    0x9C, 0xFA, 0xBA, 0x18, 0xC2, 0xB0, 0xD0, 0xEE,
    0x42, 0xB0, 0x00, 0xEE, 0xBA, 0x18, 0x02, 0xB8,
    0x32, 0x00, 0xEF, 0xBA, 0x19, 0x42, 0xB0, 0x01,
    0xEE, 0x9D, 0xC3
};

/* Lo-tech map(win 0, page 12), base 0x260, no commit */
static const unsigned char WANT_LOTECH[] = {
    0x9C, 0xFA, 0xBA, 0x60, 0x02, 0xB0, 0x0C, 0xEE, 0x9D, 0xC3
};

/* Above Board map(win 2, page 5), base 0x258, enable bit 0x80, no commit:
 * port = 0x258 | (2<<14) = 0x8258 ; AL = 5 | 0x80 = 0x85. */
static const unsigned char WANT_ABOVE[] = {
    0x9C, 0xFA, 0xBA, 0x58, 0x82, 0xB0, 0x85, 0xEE, 0x9D, 0xC3
};

int main(void)
{
    mm_provider_t ast, lt;
    const unsigned char *code;
    unsigned int len;
    mm_region_t r;

    printf("provider/board adapter verification\n");
    printf("===================================\n\n");

    /* ---- AST RAMpage through the provider seam ---- */
    mm_from_board(&ast, &board_ast_rampage286);
    printf("[AST] %s\n", ast.name);
    check("klass == MM_PROV_BOARD", ast.klass == MM_PROV_BOARD);
    check("caps has UMB|BANKSWITCH",
          (ast.caps & (MM_CAP_UMB | MM_CAP_BANKSWITCH)) == (MM_CAP_UMB | MM_CAP_BANKSWITCH));
    check("caps lacks SHADOW (card can't shadow ROM)", !(ast.caps & MM_CAP_SHADOW));

    check("map_page(52,12) == MM_OK", ast.map_page(&ast, 52, 12) == MM_OK);
    code = mm_board_last_code(&ast, &len);
    check("emitted 27 bytes", len == sizeof(WANT_AST));
    check("bytes == AST golden vector",
          len == sizeof(WANT_AST) && bytes_eq(code, WANT_AST, len));

    r.seg = 0xD000; r.blocks = 1;
    check("block_set(RW,0xD000) == MM_OK", ast.block_set(&ast, r, MM_MODE_RW) == MM_OK);
    code = mm_board_last_code(&ast, &len);
    check("seg 0xD000 routed to window 52 (select byte 0xD0)", len > 6 && code[6] == 0xD0);

    check("block_set(RO) == MM_UNSUP", ast.block_set(&ast, r, MM_MODE_RO) == MM_UNSUP);
    check("nc_set == MM_UNSUP", ast.nc_set(&ast, r, 1) == MM_UNSUP);
    check("ext_base_kb == 0", ast.ext_base_kb(&ast) == 0);

    /* ---- Lo-tech through the same adapter (generality) ---- */
    mm_from_board(&lt, &board_lotech_2mb);
    printf("\n[Lo-tech] %s\n", lt.name);
    check("map_page(0,12) == MM_OK", lt.map_page(&lt, 0, 12) == MM_OK);
    code = mm_board_last_code(&lt, &len);
    check("emitted 10 bytes", len == sizeof(WANT_LOTECH));
    check("bytes == Lo-tech golden vector",
          len == sizeof(WANT_LOTECH) && bytes_eq(code, WANT_LOTECH, len));
    r.seg = 0xE000; r.blocks = 1;
    check("block_set(RW,0xE000) == MM_OK (window 0)", lt.block_set(&lt, r, MM_MODE_RW) == MM_OK);

    /* ---- Intel Above Board Plus family: one implementation, two widths ---- */
    {
        mm_provider_t ab16, ab8;
        const unsigned char *c16, *c8;
        unsigned int l16, l8;

        mm_from_board(&ab16, &board_above_board_plus);
        mm_from_board(&ab8,  &board_above_board_plus8);
        printf("\n[Above Board] %s / %s\n", ab16.name, ab8.name);

        /* 16-bit Plus: map reproduces the high-offset golden vector */
        check("map_page(2,5) == MM_OK", ab16.map_page(&ab16, 2, 5) == MM_OK);
        c16 = mm_board_last_code(&ab16, &l16);
        check("emitted 10 bytes", l16 == sizeof(WANT_ABOVE));
        check("bytes == Above Board golden vector",
              l16 == sizeof(WANT_ABOVE) && bytes_eq(c16, WANT_ABOVE, l16));
        check("port high byte = 0x82 (0x258|(2<<14))", l16 > 4 && c16[4] == 0x82);
        check("AL = page|enable = 0x85", l16 > 6 && c16[6] == 0x85);

        /* 8-bit Plus 8: SAME emitter -> byte-identical map (control path is
         * bus-width-agnostic; this is the core "one implementation" proof) */
        check("map_page(2,5) == MM_OK", ab8.map_page(&ab8, 2, 5) == MM_OK);
        c8 = mm_board_last_code(&ab8, &l8);
        check("Plus 8 map bytes IDENTICAL to Plus (one implementation)",
              l8 == l16 && bytes_eq(c8, c16, l16));

        /* the open 8-bit gate: same model, bus width is the only difference */
        check("Plus  bus_width == 16", board_above_board_plus.bus_width == 16);
        check("Plus8 bus_width == 8",  board_above_board_plus8.bus_width == 8);

        /* range guards through the seam */
        check("map_page(window 4) rejected (>= window_count)",
              ab16.map_page(&ab16, 4, 0) != MM_OK);
        check("map_page(page 128) rejected (> max_page)",
              ab16.map_page(&ab16, 0, 128) != MM_OK);

        /* frame window mapping: C800 = frame C000 + window 2 */
        r.seg = 0xC800; r.blocks = 1;
        check("block_set(RW,0xC800) == MM_OK (window 2)",
              ab16.block_set(&ab16, r, MM_MODE_RW) == MM_OK);
    }

    /* ---- registry + convenience dispatch ---- */
    printf("\n[registry]\n");
    mm_register(&ast);
    r.seg = 0xD000; r.blocks = 1;
    check("mm_claim_umb(0xD000) routes to AST provider", mm_claim_umb(r) == MM_OK);
    r.seg = 0xD000;
    check("mm_shadow_rom(0xD000) == MM_UNSUP (no shadow provider)", mm_shadow_rom(r) == MM_UNSUP);

    printf("\n-----------------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
