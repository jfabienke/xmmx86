/*============================================================================
 * test_ck286.c - Verify the lifted 286 chipset logic (host, via I/O sim)
 *
 * Preloads the simulated 0x22/0x23 register file with each chipset's ID
 * signature and confirms detection, A20 control, chipset-cache enable, and
 * register round-trips behave as lifted from cache-kit.
 *
 * Host: cc -o test_ck286 ck_io.c ck286.c test_ck286.c
 *============================================================================*/

#include <stdio.h>
#include "ck_hal.h"

static int g_pass = 0, g_fail = 0;

static void chk(const char *what, int cond)
{
    if (cond) { printf("  [PASS] %s\n", what); g_pass++; }
    else      { printf("  [FAIL] %s\n", what); g_fail++; }
}

int main(void)
{
    const chipset_ops_t *cs;

    printf("lifted 286 chipset verification\n");
    printf("===============================\n\n");

    /* ---- nothing recognizable present ---- */
    cksim_reset();
    chk("empty bus -> ck286_detect() == NULL", ck286_detect() == 0);

    /* ---- C&T CS8221 (NEAT): index 0x60-0x6F window, A20 at RB12 (0x6F) ----
     * Detection is by the real chip's behaviour: a readable index latch on
     * 0x22 plus a data port that answers in-window (0x60-0x6F) and floats
     * (0xFF) out-of-window. (Verified against 86Box neat.c on a NEAT-286.) */
    printf("\n[NEAT CS8221]\n");
    cksim_reset();
    cksim_set_reg_window(0x60, 0x6F);  /* model the real NEAT decoded window */
    cs = ck286_detect();
    chk("detected as NEAT", cs == &ops_ct_neat);
    chk("info_only == 0 (now controllable)", cs && cs->info_only == 0);
    chk("shadow_regions == 16", cs && cs->shadow_regions == 16);
    cs->a20_set(1);
    chk("a20_set(1) clears RB12 0x6F GA20 bit", (cksim_get_reg(0x6F) & 0x02) == 0);
    chk("a20_get() == 1", cs->a20_get() == 1);
    cs->a20_set(0);
    chk("a20_set(0) sets RB12 0x6F GA20 bit", (cksim_get_reg(0x6F) & 0x02) != 0);
    chk("a20_get() == 0 after clear", cs->a20_get() == 0);
    cs->reg_write(0x6A, 0x55);
    chk("reg_read/write round-trip (in-window)", cs->reg_read(0x6A) == 0x55);

    /* real shadow: D0000 = region 4. RB1(0x65) bit2 = ROM D off, bit6 = writable;
     * RB4(0x68) bit4 = enable D0000 shadow. */
    chk("shadow_set(4,RW) == HAL_OK", cs->shadow_set(4, SHADOW_RW) == HAL_OK);
    chk("  RB1 0x65 bit2 set (ROM D disabled)", (cksim_get_reg(0x65) & 0x04) != 0);
    chk("  RB1 0x65 bit6 clear (writable)",     (cksim_get_reg(0x65) & 0x40) == 0);
    chk("  RB4 0x68 bit4 set (D0000 enabled)",  (cksim_get_reg(0x68) & 0x10) != 0);
    chk("shadow_get(4) == SHADOW_RW", cs->shadow_get(4) == SHADOW_RW);
    cs->shadow_set(4, SHADOW_RO);
    chk("RO -> RB1 0x65 bit6 set (write-protect)", (cksim_get_reg(0x65) & 0x40) != 0);
    chk("shadow_get(4) == SHADOW_RO", cs->shadow_get(4) == SHADOW_RO);
    cs->shadow_set(4, SHADOW_DISABLED);
    chk("DISABLED -> RB4 0x68 bit4 clear", (cksim_get_reg(0x68) & 0x10) == 0);
    chk("shadow_get(4) == SHADOW_DISABLED", cs->shadow_get(4) == SHADOW_DISABLED);

    /* ---- Headland HT12: ID 0x1x @0x17, cache reg 0x10, port-92 A20 ---- */
    printf("\n[Headland HT12]\n");
    cksim_reset();
    cksim_set_reg(0x17, 0x12);     /* HT12 ID pattern 0x1x */
    cs = ck286_detect();
    chk("detected as HT12", cs == &ops_headland_ht12);
    cs->cache_set(1);
    chk("cache_set(1) sets reg 0x10 bit0", (cksim_get_reg(0x10) & 0x01) != 0);
    chk("cache_get() == ENABLED", cs->cache_get() == CACHE_ENABLED);
    cs->cache_set(0);
    chk("cache_get() == DISABLED after clear", cs->cache_get() == CACHE_DISABLED);
    cs->a20_set(1);
    chk("port-92 A20 set (bit1 on, reset bit off)",
        (cksim_get_p92() & 0x02) != 0 && (cksim_get_p92() & 0x01) == 0);

    /* ---- C&T 82C235 (SCAT): version 0x01 @0x40 + ROM-enable @0x48, cache reg 0x14 ---- */
    printf("\n[SCAT 82C235]\n");
    cksim_reset();
    cksim_set_reg(0x40, 0x01);      /* version = plain 82C235 (live 86Box value) */
    cksim_set_reg(0x48, 0xC0);      /* ROM-enable programmed (corroborates != 0xFF) */
    cs = ck286_detect();
    chk("detected as SCAT", cs == &ops_ct_scat);
    cs->cache_set(1);
    chk("cache_set(1) sets reg 0x14 bit0", (cksim_get_reg(0x14) & 0x01) != 0);

    /* real shadow/UMB (D0000 = region 4): 0x48 bit2 = ROM D off (per-32K), 0x49
     * bit2 = writable, 0x4B bit4 = enable D0000 shadow. */
    chk("shadow_set(4,RW) == HAL_OK", cs->shadow_set(4, SHADOW_RW) == HAL_OK);
    chk("  0x48 bit2 clear (ROM D disabled)", (cksim_get_reg(0x48) & 0x04) == 0);
    chk("  0x49 bit2 clear (writable)",       (cksim_get_reg(0x49) & 0x04) == 0);
    chk("  0x4B bit4 set (D0000 enabled)",    (cksim_get_reg(0x4B) & 0x10) != 0);
    chk("shadow_get(4) == SHADOW_RW", cs->shadow_get(4) == SHADOW_RW);
    cs->shadow_set(4, SHADOW_RO);
    chk("RO -> 0x49 bit2 set (write-protect)", (cksim_get_reg(0x49) & 0x04) != 0);
    chk("shadow_get(4) == SHADOW_RO", cs->shadow_get(4) == SHADOW_RO);
    cs->shadow_set(4, SHADOW_DISABLED);
    chk("DISABLED -> 0x4B bit4 clear",         (cksim_get_reg(0x4B) & 0x10) == 0);
    chk("DISABLED -> 0x48 bit2 set (ROM back)", (cksim_get_reg(0x48) & 0x04) != 0);
    chk("shadow_get(4) == SHADOW_DISABLED", cs->shadow_get(4) == SHADOW_DISABLED);
    /* E0000 = region 8 -> the other shadow-enable register 0x4C, bit0 */
    chk("shadow_set(8,RW) uses 0x4C bit0",
        cs->shadow_set(8, SHADOW_RW) == HAL_OK && (cksim_get_reg(0x4C) & 0x01) != 0);
    chk("shadow_get(8) == SHADOW_RW", cs->shadow_get(8) == SHADOW_RW);
    chk("shadow_set(16) out of range -> PARAM", cs->shadow_set(16, SHADOW_RW) == HAL_ERR_PARAM);
    chk("SCAT reports 16 shadow regions", cs->shadow_regions == 16);

    /* ---- VLSI VL82C311 (0xBx) vs VL82C100 (0xAx) via reg 0xFF ---- */
    printf("\n[VLSI]\n");
    cksim_reset(); cksim_set_reg(0xFF, 0xB5);
    cs = ck286_detect();
    chk("0xBx -> VL82C311 (more specific wins)", cs == &ops_vlsi_vl82c311);
    cksim_reset(); cksim_set_reg(0xFF, 0xA3);
    cs = ck286_detect();
    chk("0xAx -> VL82C100", cs == &ops_vlsi_vl82c100);

    printf("\n-------------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
