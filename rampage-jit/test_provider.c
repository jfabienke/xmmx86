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
