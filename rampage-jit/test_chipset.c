/*============================================================================
 * test_chipset.c - Verify the chipset adapter through the mm_provider seam
 *
 * Fakes each chipset via the ck_io host I/O simulation, drives it through
 * mm_chipset_autodetect / the mm_a20_* facility, exercises NEAT's real
 * shadow/UMB write side, and composes a chipset with the AST board to show
 * the seam routing a UMB to the 0-wait motherboard chipset.
 *
 * Host: cc -o test_chipset mm_provider.c mm_adapt_chipset.c mm_adapt_board.c \
 *           board.c jit.c ck286.c ck_io.c test_chipset.c
 *============================================================================*/

#include <stdio.h>
#include "mm_provider.h"
#include "ck_hal.h"
#include "board.h"

static int g_pass = 0, g_fail = 0;
static void chk(const char *what, int cond)
{
    if (cond) { printf("  [PASS] %s\n", what); g_pass++; }
    else      { printf("  [FAIL] %s\n", what); g_fail++; }
}

static void fake_neat(void)
{
    cksim_reset();
    cksim_set_reg_window(0x60, 0x6F);  /* model the real NEAT decoded register window */
}

int main(void)
{
    mm_provider_t chip, ht, board;
    mm_region_t r;

    printf("chipset adapter verification\n");
    printf("============================\n\n");

    /* ---- NEAT: now a real shadow/UMB provider ---- */
    printf("[NEAT CS8221]\n");
    fake_neat();
    chk("mm_chipset_autodetect() == MM_OK", mm_chipset_autodetect(&chip) == MM_OK);
    chk("klass == MM_PROV_CHIPSET", chip.klass == MM_PROV_CHIPSET);
    chk("name == NEAT", chip.name == ops_ct_neat.name);
    chk("caps has SHADOW|UMB|READBACK",
        (chip.caps & (MM_CAP_SHADOW | MM_CAP_UMB | MM_CAP_READBACK))
            == (MM_CAP_SHADOW | MM_CAP_UMB | MM_CAP_READBACK));
    chk("region_count == 16 (C0000-FFFFF, 16K blocks)", chip.region_count(&chip) == 16);

    /* A20 via the facility, delegated to NEAT's RB12 (0x6F) GA20 gate.
     * GA20 is inverted: clearing bit1 enables A20. */
    chk("mm_a20_name() == NEAT", mm_a20_name() == ops_ct_neat.name);
    chk("mm_a20_set(1); RB12 0x6F GA20 bit cleared", (mm_a20_set(1), cksim_get_reg(0x6F) & 0x02) == 0);
    chk("mm_a20_get() == 1", mm_a20_get() == 1);

    /* block_set(RW) on D0000 -> NEAT shadow registers */
    r.seg = 0xD000; r.blocks = 1;
    chk("block_set(0xD000, RW) == MM_OK", chip.block_set(&chip, r, MM_MODE_RW) == MM_OK);
    chk("  RB1 0x65 bit2 set (ROM D off)",  (cksim_get_reg(0x65) & 0x04) != 0);
    chk("  RB1 0x65 bit6 clear (writable)", (cksim_get_reg(0x65) & 0x40) == 0);
    chk("  RB4 0x68 bit4 set (D0000 shadow)", (cksim_get_reg(0x68) & 0x10) != 0);
    {
        int mode = -1;
        chk("block_get(0xD000) == MM_OK", chip.block_get(&chip, 0xD000, &mode) == MM_OK);
        chk("  mode == MM_MODE_RW", mode == MM_MODE_RW);
    }
    chk("nc_set == MM_UNSUP (NEAT has no NC regions)", chip.nc_set(&chip, r, 1) == MM_UNSUP);

    /* ---- HT12: still info-only, routes A20 to port 0x92 ---- */
    printf("\n[Headland HT12]\n");
    cksim_reset();
    cksim_set_reg(0x17, 0x12);
    chk("autodetect HT12", mm_chipset_autodetect(&ht) == MM_OK && ht.name == ops_headland_ht12.name);
    chk("HT12 caps lacks SHADOW (still info-only)", !(ht.caps & MM_CAP_SHADOW));
    chk("mm_a20_set(1) drives port 0x92 (bit1 on, reset off)",
        mm_a20_set(1) == HAL_OK && (cksim_get_p92() & 0x02) != 0 && (cksim_get_p92() & 0x01) == 0);

    /* ---- SCAT: real NC-region provider (boundary reg 0x1C, 64 KB units) ---- */
    printf("\n[C&T SCAT: NC region]\n");
    cksim_reset();
    cksim_set_reg(0x40, 0x01); cksim_set_reg(0x48, 0xC0); cksim_set_reg(0x4D, 0x06);
    chk("autodetect SCAT", mm_chipset_autodetect(&chip) == MM_OK
                            && chip.name == ops_ct_scat.name);
    chk("caps has MM_CAP_NONCACHE", (chip.caps & MM_CAP_NONCACHE) != 0);
    r.seg = 0x4000; r.blocks = 8;                    /* base 256 KB, size 128 KB (64K-aligned) */
    chk("nc_set(enable) routes to nc_write == MM_OK", chip.nc_set(&chip, r, 1) == MM_OK);
    chk("  SCAT boundary reg 0x1C = 256/64 = 4", cksim_get_reg(0x1C) == 4);
    chk("nc_set(disable) routes to nc_clear == MM_OK", chip.nc_set(&chip, r, 0) == MM_OK);
    chk("  disable -> SCAT boundary reg 0x1C = 0xFF", cksim_get_reg(0x1C) == 0xFF);

    /* ---- SCAMP: 0x0E is ABAXS (VGA shadow), must NOT advertise NC ---- */
    printf("\n[VLSI SCAMP: no NC (protects ABAXS 0x0E)]\n");
    cksim_reset(); cksim_set_ports(0xEC, 0xED);
    cksim_set_reg(0x00, 0xD0);
    chk("autodetect SCAMP", mm_chipset_autodetect(&chip) == MM_OK
                            && chip.name == ops_vlsi_scamp.name);
    chk("SCAMP lacks MM_CAP_NONCACHE", (chip.caps & MM_CAP_NONCACHE) == 0);

    /* ---- composition: chipset UMB wins over board (0-wait motherboard RAM) ---- */
    printf("\n[composition: chipset + board]\n");
    fake_neat();
    mm_chipset_autodetect(&chip);
    mm_from_board(&board, &board_ast_rampage286);
    mm_register(&chip);    /* chipset registered first -> preferred for UMB */
    mm_register(&board);
    r.seg = 0xD000; r.blocks = 1;
    chk("mm_claim_umb(0xD000) == MM_OK", mm_claim_umb(r) == MM_OK);
    chk("served by CHIPSET (NEAT RB4 0x68 bit4 set)", (cksim_get_reg(0x68) & 0x10) != 0);
    chk("A20 handler is the chipset's", mm_a20_name() == ops_ct_neat.name);
    chk("A20 set/get via chipset facility", (mm_a20_set(1), mm_a20_get()) == 1);

    printf("\n----------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
