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
    cksim_set_reg(0x4D, 0x06);      /* DRAM cfg nibble >= 4: shadow is R/W-backable */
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

    /* NC boundary (reg 0x1C, 64 KB units; everything above the boundary is NC) */
    chk("SCAT advertises 1 NC region", cs->nc_count == 1);
    chk("SCAT NC granularity 64 KB", cs->nc_granularity == 64);
    chk("nc_write(0, 15 MB boundary) OK", cs->nc_write(0, 15360UL, 0UL) == HAL_OK);
    chk("  boundary reg 0x1C = 15360/64 = 240", cksim_get_reg(0x1C) == 240);
    {
        nc_region_t nr;
        chk("nc_read boundary = 15360 KB, active",
            cs->nc_read(0, &nr) == HAL_OK && nr.base_kb == 15360UL && nr.active);
    }
    chk("nc_write rejects non-64K base", cs->nc_write(0, 15360UL + 32UL, 0UL) == HAL_ERR_PARAM);
    chk("nc_clear -> 0x1C = 0xFF (NC off)",
        cs->nc_clear(0) == HAL_OK && cksim_get_reg(0x1C) == 0xFF);

    /* DRAM gate: 0x4D low nibble < 4 -> shadow not R/W-backable -> refuse enable
     * (but DISABLED/revert still allowed). PROVEN on deskmaster286 (0x4D=0x06 @4MB
     * gave R/W; a low-DRAM 0x4D=0x02 gives no writable shadow). */
    cksim_set_reg(0x4D, 0x02);
    chk("low DRAM (0x4D nibble 2) -> RW refused (UNSUP)", cs->shadow_set(4, SHADOW_RW) == HAL_ERR_UNSUP);
    chk("low DRAM -> DISABLED still allowed", cs->shadow_set(4, SHADOW_DISABLED) == HAL_OK);
    cksim_set_reg(0x4D, 0x06);      /* restore R/W-backable for any later checks */

    /* ---- VLSI VL82C311 (0xBx) vs VL82C100 (0xAx) via reg 0xFF ---- */
    printf("\n[VLSI]\n");
    cksim_reset(); cksim_set_reg(0xFF, 0xB5);
    cs = ck286_detect();
    chk("0xBx -> VL82C311 (more specific wins)", cs == &ops_vlsi_vl82c311);
    cksim_reset(); cksim_set_reg(0xFF, 0xA3);
    cs = ck286_detect();
    chk("0xAx -> VL82C100", cs == &ops_vlsi_vl82c100);

    /* ===== lifted UMB_DRVR chipsets (ck_shadow.c) ===================== *
     * Detection + a RW/DISABLED shadow round-trip through the generic engine.
     * These carry wp_present=0 (WP INFERRED, left untouched), so shadow_get
     * reports RW whenever a region is enabled - RO is not distinguished. */

    /* ---- Class A (0x22/0x23) ---- */
    printf("\n[C&T 82C30x /C=04]\n");
    cksim_reset();
    cksim_set_reg(0x09, 0x00);          /* bits2,3 clear */
    cksim_set_reg(0x0D, 0xFF);          /* all C-shadow off at boot (presence gate) */
    cs = ck286_detect();
    chk("detected as 82C30x", cs == &ops_ct_82c30x);
    chk("shadow_set(0,RW)==OK", cs && cs->shadow_set(0, SHADOW_RW) == HAL_OK);
    chk("region0 enable = 0x0D bit0 cleared (active-low)", (cksim_get_reg(0x0D) & 0x01) == 0);
    chk("shadow_get(0)==RW", cs->shadow_get(0) == SHADOW_RW);
    cs->shadow_set(4, SHADOW_RW);
    chk("region4 -> 0x0E bit0", (cksim_get_reg(0x0E) & 0x01) == 0);
    cs->shadow_set(0, SHADOW_DISABLED);
    chk("shadow_get(0)==DISABLED", cs->shadow_get(0) == SHADOW_DISABLED);

    printf("\n[ETEQ 82C491 /C=06]\n");
    cksim_reset();
    cksim_set_reg(0x12, 0x0A);          /* bits1,3 set */
    cs = ck286_detect();
    chk("detected as ETEQ 82C491", cs == &ops_eteq_82c491);
    cs->shadow_set(0, SHADOW_RW);
    chk("region0 -> 0x13 bit0 (active-high)", (cksim_get_reg(0x13) & 0x01) != 0);
    cs->shadow_set(8, SHADOW_RW);
    chk("region8 -> 0x14 bit0 (E)", (cksim_get_reg(0x14) & 0x01) != 0);
    chk("shadow_get(8)==RW", cs->shadow_get(8) == SHADOW_RW);

    printf("\n[SiS 85C401 /C=18]\n");
    cksim_reset();
    cksim_set_reg(0x00, 0x01);          /* bits7,6 clear, non-zero */
    cs = ck286_detect();
    chk("detected as SiS 85C401", cs == &ops_sis_85c401);
    cs->shadow_set(2, SHADOW_RW);       /* region2 -> 32K seg 1 -> 0x63 bit1 */
    chk("region2 -> 0x63 bit1 (per-32K)", (cksim_get_reg(0x63) & 0x02) != 0);

    /* ---- Class B (0x22/0x24) ---- */
    printf("\n[C&T 82C28x /C=07]\n");
    cksim_reset(); cksim_set_ports(0x22, 0x24);
    cksim_set_reg(0x11, 0x00);          /* bit3 clear */
    cs = ck286_detect();
    chk("detected as C&T 82C28x", cs == &ops_ct_82c28x);
    chk("uses data port 0x24", cs && cs->data_port == 0x24);
    cs->shadow_set(0, SHADOW_RW);
    chk("region0 -> 0x12 bit0", (cksim_get_reg(0x12) & 0x01) != 0);
    cs->shadow_set(8, SHADOW_RW);
    chk("region8 -> 0x13 bit4 (E high nibble)", (cksim_get_reg(0x13) & 0x10) != 0);

    printf("\n[OPTi 82C496 /C=08]\n");
    cksim_reset(); cksim_set_ports(0x22, 0x24);
    cksim_set_reg(0x11, 0x08);          /* c07 fails (bit3 set) */
    cksim_set_reg(0x32, 0x00);          /* c08: bit3 clear */
    cs = ck286_detect();
    chk("detected as OPTi 82C496", cs == &ops_opti_82c496);
    cs->shadow_set(0, SHADOW_RW);
    chk("region0 -> 0x33 bit0", (cksim_get_reg(0x33) & 0x01) != 0);

    printf("\n[OPTi 82C391 /C=09]\n");
    cksim_reset(); cksim_set_ports(0x22, 0x24);
    cksim_set_reg(0x11, 0x08);          /* c07 fail */
    cksim_set_reg(0x32, 0x08);          /* c08 fail (bit3 set) */
    cksim_set_reg(0x26, 0x00);          /* c09: bit6 clear */
    cs = ck286_detect();
    chk("detected as OPTi 82C391", cs == &ops_opti_82c391);
    chk("models 8 C/D regions", cs && cs->shadow_regions == 8);
    cs->shadow_set(3, SHADOW_RW);
    chk("region3 -> 0x23 bit3", (cksim_get_reg(0x23) & 0x08) != 0);

    printf("\n[SiS 82C382 /C=14]\n");
    cksim_reset(); cksim_set_ports(0x22, 0x24);
    cksim_set_reg(0x11, 0x08);          /* c07 fail */
    cksim_set_reg(0x32, 0x08);          /* c08 fail */
    cksim_set_reg(0x26, 0x40);          /* c09 fail (bit6 set) */
    cksim_set_reg(0x15, 0x00);          /* c14: bit6 clear */
    cs = ck286_detect();
    chk("detected as SiS 82C382", cs == &ops_sis_82c382);
    cs->shadow_set(0, SHADOW_RW);
    chk("region0 -> 0x12 bit0", (cksim_get_reg(0x12) & 0x01) != 0);

    /* empty 0x24 bus -> none of the Class B parts false-match */
    cksim_reset(); cksim_set_ports(0x22, 0x24);
    cksim_set_reg(0x11, 0xFF); cksim_set_reg(0x32, 0xFF);
    cksim_set_reg(0x26, 0xFF); cksim_set_reg(0x15, 0xFF);
    chk("floating 0x24 bus -> no Class B match", ck286_detect() == 0);

    /* ---- Class C (0xEC/0xED): VLSI SCAMP/TOPCAT + SUNTAC ---- */
    printf("\n[VLSI SCAMP /C=12]\n");
    cksim_reset(); cksim_set_ports(0xEC, 0xED);
    cksim_set_reg(0x00, 0xD0);          /* reg0 & 0xF8 == 0xD0 */
    cs = ck286_detect();
    chk("detected as VLSI SCAMP", cs == &ops_vlsi_scamp);
    chk("uses ports 0xEC/0xED", cs && cs->index_port == 0xEC && cs->data_port == 0xED);
    cs->shadow_set(0, SHADOW_RW);
    /* SCAMP encoding (86Box scamp.c): field bit0=write-int, bit1=read-int -> RW=RI|WI=0x03 */
    chk("region0 (C0000) RW -> reg 0x0F (CAXS) field = RI|WI (0x03)", (cksim_get_reg(0x0F) & 0x03) == 0x03);
    chk("shadow_get(0)==RW", cs->shadow_get(0) == SHADOW_RW);
    cs->shadow_set(0, SHADOW_RO);
    chk("RO -> reg 0x0F field = RI|WE (0x02)", (cksim_get_reg(0x0F) & 0x03) == 0x02);
    chk("shadow_get(0)==RO", cs->shadow_get(0) == SHADOW_RO);
    cs->shadow_set(4, SHADOW_RW);
    chk("region4 (D0000) RW -> reg 0x10 (DAXS) = RI|WI (0x03)", (cksim_get_reg(0x10) & 0x03) == 0x03);
    cs->shadow_set(0, SHADOW_DISABLED);
    chk("shadow_get(0)==DISABLED", cs->shadow_get(0) == SHADOW_DISABLED);
    /* REMP384 un-gate (PROVEN on 86Box cmdsl386sx25 2026-07-06): an RW/RO enable
     * must clear the global RAMMAP(0x03) bit4 remap gate, else C/D stays external
     * (open-bus FF -> verify fails -> 0 UMBs). DISABLED must NOT touch RAMMAP. */
    cksim_set_reg(0x03, 0x35);          /* real cmdsl386sx25 initial (REMP384 set) */
    cs->shadow_set(2, SHADOW_RW);
    chk("SCAMP RW clears RAMMAP(0x03) REMP384 (0x35->0x25)", (cksim_get_reg(0x03) & 0x10) == 0);
    cksim_set_reg(0x03, 0x10);
    cs->shadow_set(2, SHADOW_RO);
    chk("SCAMP RO also clears REMP384", (cksim_get_reg(0x03) & 0x10) == 0);
    cksim_set_reg(0x03, 0x00);
    cs->shadow_set(2, SHADOW_DISABLED);
    chk("SCAMP DISABLED leaves RAMMAP untouched", cksim_get_reg(0x03) == 0x00);

    /* NC region (DMA-safe non-cacheable window): base+size at index 0x0D/0x0E in
     * 64 KB units (lifted from cache-kit config_nc_vlsi) -- the mm_make_noncacheable
     * -> chip_nc_set -> nc_write path used to keep a DMA-NIC buffer coherent. */
    chk("SCAMP advertises 1 NC region", cs->nc_count == 1);
    chk("SCAMP NC granularity 64 KB", cs->nc_granularity == 64);
    chk("nc_write(0, 4096KB, 128KB) OK", cs->nc_write(0, 4096UL, 128UL) == HAL_OK);
    chk("  base reg 0x0D = 4096/64 = 64", cksim_get_reg(0x0D) == 64);
    chk("  size reg 0x0E = 128/64 = 2", cksim_get_reg(0x0E) == 2);
    {
        nc_region_t nr;
        chk("nc_read base = 4096 KB", cs->nc_read(0, &nr) == HAL_OK && nr.base_kb == 4096UL);
        chk("nc_read size = 128 KB, active", nr.size_kb == 128UL && nr.active);
    }
    chk("nc_write rejects unaligned size", cs->nc_write(0, 4096UL, 100UL) == HAL_ERR_PARAM);
    chk("nc_write rejects idx != 0", cs->nc_write(1, 4096UL, 128UL) == HAL_ERR_PARAM);
    chk("unaligned/idx rejects didn't touch regs", cksim_get_reg(0x0D) == 64 && cksim_get_reg(0x0E) == 2);
    chk("nc_clear(0) OK", cs->nc_clear(0) == HAL_OK);
    chk("  clear -> size reg 0x0E = 0 (window off)", cksim_get_reg(0x0E) == 0);

    printf("\n[VLSI TOPCAT /C=13]\n");
    cksim_reset(); cksim_set_ports(0xEC, 0xED);
    cksim_set_reg(0x00, 0xE0);          /* reg0 & 0xEC == 0xE0 (not SCAMP) */
    cs = ck286_detect();
    chk("detected as VLSI TOPCAT", cs == &ops_vlsi_topcat);
    cksim_set_reg(0x03, 0x10);          /* REMP384 set */
    cs->shadow_set(0, SHADOW_RW);
    chk("region0 (C0000) RW -> reg 0x11 field = write+read (0x03)", (cksim_get_reg(0x11) & 0x03) == 0x03);
    chk("TOPCAT RW also clears RAMMAP REMP384", (cksim_get_reg(0x03) & 0x10) == 0);

    printf("\n[SUNTAC ST62C24x /C=15]\n");
    cksim_reset(); cksim_set_ports(0xEC, 0xED);
    cksim_set_reg(0x00, 0x12);          /* ST62C241 ID */
    cksim_set_reg(0x06, 0x00);          /* not EMS mode */
    cs = ck286_detect();
    chk("detected as SUNTAC", cs == &ops_suntac_st62c24x);
    cs->shadow_set(0, SHADOW_RW);
    chk("master enable reg 0x06 bit0", (cksim_get_reg(0x06) & 0x01) != 0);
    chk("RW -> 0x0A bit0 clear (writable)", (cksim_get_reg(0x0A) & 0x01) == 0);
    chk("shadow_get(0)==RW", cs->shadow_get(0) == SHADOW_RW);
    cksim_reset(); cksim_set_ports(0xEC, 0xED);
    cksim_set_reg(0x00, 0x20); cksim_set_reg(0x06, 0x04);  /* EMS mode set */
    chk("SUNTAC in EMS mode -> refused", ck286_detect() == 0);

    /* ---- /C=02 VLSI VL82C20x (port 0x9F, 8x-arm 16-bit reg) ---- */
    printf("\n[VLSI VL82C20x /C=02]\n");
    cksim_reset();
    cksim_set_vl20x(0xC0, 0xC0);        /* valid signature: AH==AL, C0C0 set, 0303 clr */
    cs = ck286_detect();
    chk("detected as VLSI VL82C20x", cs == &ops_vlsi_vl82c20x);
    chk("uses port 0x9F", cs && cs->index_port == 0x9F && cs->data_port == 0x9F);
    cs->shadow_set(0, SHADOW_RW);       /* region0 -> C0000 (64K seg bit2) */
    chk("C0000 RW -> RER(AH) bit2 set",     (((cksim_get_vl20x() >> 8) >> 2) & 1) == 1);
    chk("C0000 RW -> WPR(AL) bit2 clear",   ((cksim_get_vl20x() >> 2) & 1) == 0);  /* clear = writeable */
    chk("shadow_get(0)==RW", cs->shadow_get(0) == SHADOW_RW);
    cs->shadow_set(0, SHADOW_RO);
    chk("RO -> WPR(AL) bit2 set (protected)", ((cksim_get_vl20x() >> 2) & 1) == 1);
    chk("RO -> RER(AH) bit2 still set",     (((cksim_get_vl20x() >> 8) >> 2) & 1) == 1);
    chk("shadow_get(0)==RO", cs->shadow_get(0) == SHADOW_RO);
    cs->shadow_set(4, SHADOW_RW);       /* region4 -> D0000 (64K seg bit3) */
    chk("D0000 RW -> AH bit3 set", (((cksim_get_vl20x() >> 8) >> 3) & 1) == 1);
    cs->shadow_set(0, SHADOW_DISABLED);
    chk("DISABLED -> AH bit2 clear", (((cksim_get_vl20x() >> 8) >> 2) & 1) == 0);
    chk("shadow_get(0)==DISABLED", cs->shadow_get(0) == SHADOW_DISABLED);
    /* signature rejection: floating bus (0xFFFF) fails 0x0303-clear */
    cksim_reset(); cksim_set_vl20x(0xFF, 0xFF);
    chk("0xFFFF float -> not VL82C20x", ck286_detect() != &ops_vlsi_vl82c20x);

    /* ---- /C=10 OPTi 82C682 (EISA nibble bank 0xC36-0xC3F) ---- */
    printf("\n[OPTi 82C682 /C=10]\n");
    cksim_reset();
    cksim_set_eisa(1);                                          /* EISA machine present */
    { int i; for (i = 0; i < 10; i++) cksim_set_682(i, 0x3); }  /* all RE+WE: valid signature */
    cs = ck286_detect();
    chk("detected as OPTi 82C682", cs == &ops_opti_82c682);
    chk("uses port bank 0xC36", cs && cs->index_port == 0xC36);
    cs->shadow_set(0, SHADOW_RW);       /* region0 -> C0000 nibble at port 0xC36 (idx0) */
    chk("C0000 RW -> nibble 0x3 (RE+WE)", cksim_get_682(0) == 0x3);
    chk("shadow_get(0)==RW", cs->shadow_get(0) == SHADOW_RW);
    cs->shadow_set(0, SHADOW_RO);
    chk("RO -> nibble 0x1 (RE only)", cksim_get_682(0) == 0x1);
    chk("shadow_get(0)==RO", cs->shadow_get(0) == SHADOW_RO);
    cs->shadow_set(7, SHADOW_RW);       /* region7 -> DC000 nibble at port 0xC3D (idx7) */
    chk("region7 -> nibble idx7 == 0x3", cksim_get_682(7) == 0x3);
    chk("region0 nibble idx0 untouched by region7", cksim_get_682(0) == 0x1);
    cs->shadow_set(0, SHADOW_DISABLED);
    chk("DISABLED -> nibble 0x8 (ROM)", cksim_get_682(0) == 0x8);
    chk("shadow_get(0)==DISABLED", cs->shadow_get(0) == SHADOW_DISABLED);
    /* float rejection: all-0xF nibbles -> word 0xFFFF & 0x4444 != 0 (EISA present, so
     * this exercises the nibble-signature reject, not the EISA gate) */
    cksim_reset();
    cksim_set_eisa(1);
    { int i; for (i = 0; i < 10; i++) cksim_set_682(i, 0xF); }
    chk("0xF float -> not 82C682", ck286_detect() != &ops_opti_82c682);

    /* EISA machine gate: an otherwise-valid nibble signature on a NON-EISA box must
     * NOT detect -- c10_probe returns 0 before it ever pokes 0xC36-0xC3F. */
    cksim_reset();                                              /* sim_eisa defaults to 0 */
    { int i; for (i = 0; i < 10; i++) cksim_set_682(i, 0x3); }  /* valid signature, but not EISA */
    chk("non-EISA box -> not 82C682 (EISA gate)", ck286_detect() != &ops_opti_82c682);
    cksim_set_eisa(1);
    chk("same box marked EISA -> now detects 82C682", ck286_detect() == &ops_opti_82c682);

    /* ---- /C=17 SiS 85C310 (idx 0x83 window, coarse GLOBAL shadow) ---- */
    printf("\n[SiS 85C310 /C=17]\n");
    cksim_reset();
    cksim_set_sis(0x00, 0x00);          /* install SiS; Reg00=Reg01=0 (shadow off) */
    cksim_set_reg(0x03, 0x00);          /* reg03 bit6 clear = present/unlocked */
    cs = ck286_detect();
    chk("detected as SiS 85C310", cs == &ops_sis_85c310);
    chk("uses 0x22/0x23", cs && cs->index_port == 0x22 && cs->data_port == 0x23);
    cs->shadow_set(0, SHADOW_RW);       /* region0 -> C0000 (64K) */
    chk("C RW -> Reg00 CEN+WREN set", (cksim_get_sis(0) & 0x03) == 0x03);
    chk("C RW -> Reg01 RDEN set",     (cksim_get_sis(1) & 0x40) == 0x40);
    chk("shadow_get(0)==RW", cs->shadow_get(0) == SHADOW_RW);
    cs->shadow_set(0, SHADOW_RO);
    chk("C RO -> Reg00 WREN clear (global protect)", (cksim_get_sis(0) & 0x02) == 0x00);
    chk("C RO -> CEN still set",       (cksim_get_sis(0) & 0x01) == 0x01);
    chk("shadow_get(0)==RO", cs->shadow_get(0) == SHADOW_RO);
    cs->shadow_set(4, SHADOW_RW);       /* region4 -> D0000 needs the 128K bit */
    chk("D RW -> Reg00 128K bit set",  (cksim_get_sis(0) & 0x08) == 0x08);
    chk("shadow_get(4)==RW", cs->shadow_get(4) == SHADOW_RW);
    chk("GLOBAL WP: get(0) also RW now", cs->shadow_get(0) == SHADOW_RW);  /* D-RW re-enabled global write */
    cs->shadow_set(0, SHADOW_DISABLED); /* clears C enable (coarse -> drops all) */
    chk("C disabled -> Reg00 CEN clear", (cksim_get_sis(0) & 0x01) == 0x00);
    chk("shadow_get(0)==DISABLED", cs->shadow_get(0) == SHADOW_DISABLED);
    /* no SiS installed -> idx-0x83 window floats 0xFF -> not detected */
    cksim_reset(); cksim_set_reg(0x03, 0x00);
    chk("no SiS window -> not 85C310", ck286_detect() != &ops_sis_85c310);

    /* ---- Class A stragglers: Forex + Zymos (0x22/0x23) ---- */
    printf("\n[Forex FRX36C300 /C=03]\n");
    cksim_reset();
    cksim_set_reg(0x09, 0xC0);          /* b7,b6=1 b5=0 -> &0xE0==0xC0 */
    cs = ck286_detect();
    chk("detected as Forex", cs == &ops_forex_frx36c300);
    cs->shadow_set(0, SHADOW_RW);
    chk("region0 -> 0x0B bit0 (32K seg0)", (cksim_get_reg(0x0B) & 0x01) != 0);
    chk("global ROM open reg09 |= 0x30", (cksim_get_reg(0x09) & 0x30) == 0x30);
    cs->shadow_set(2, SHADOW_RW);
    chk("region2 -> 0x0B bit1 (32K seg1)", (cksim_get_reg(0x0B) & 0x02) != 0);
    cs->shadow_set(12, SHADOW_RW);
    chk("region12 (F) -> 0x0B bit6 (64K)", (cksim_get_reg(0x0B) & 0x40) != 0);
    chk("shadow_get(0)==RW", cs->shadow_get(0) == SHADOW_RW);
    /* NC boundary (reg 0x15, 1 MB units) */
    chk("Forex advertises 1 NC region", cs->nc_count == 1);
    chk("nc_write(0, 15 MB) -> 0x15 = 15",
        cs->nc_write(0, 15360UL, 0UL) == HAL_OK && cksim_get_reg(0x15) == 15);
    chk("nc_write rejects non-1MB base", cs->nc_write(0, 15360UL + 64UL, 0UL) == HAL_ERR_PARAM);
    chk("nc_clear -> 0x15 = 0xFF", cs->nc_clear(0) == HAL_OK && cksim_get_reg(0x15) == 0xFF);

    printf("\n[Zymos e88C311 /C=11]\n");
    cksim_reset();
    cksim_set_reg(0x46, 0x04);          /* nibble 4 (valid), non-zero */
    cs = ck286_detect();
    chk("detected as Zymos", cs == &ops_zymos_e88c311);
    cs->shadow_set(0, SHADOW_RW);
    chk("region0 -> 0x42 field0 map", (cksim_get_reg(0x42) & 0x03) == 0x01);
    chk("config re-locked (reg 0x10 == 1)", cksim_get_reg(0x10) == 0x01);
    chk("shadow_get(0)==RW", cs->shadow_get(0) == SHADOW_RW);

    /* full empty-bus sweep: nothing (Forex/Zymos included) false-matches */
    cksim_reset();
    chk("empty 0x22/0x23 bus -> no chipset (incl Forex/Zymos)", ck286_detect() == 0);

    /* ---- /C=16 TI TACT83442 (16-bit WORD bus: addr 0x26, data 0x24) ---- */
    printf("\n[TI TACT83442 /C=16]\n");
    cksim_reset();
    cksim_tact_install(1);              /* seeds reg0/0x02/0x06/0x07/0x00FF signature */
    cs = ck286_detect();
    chk("detected as TI TACT83442", cs == &ops_ti_tact83442);
    chk("uses word ports 0x26/0x24", cs && cs->index_port == 0x26 && cs->data_port == 0x24);
    chk("12 regions (C0000-EFFFF)", cs && cs->shadow_regions == 12);
    /* region 0 = C0000 = page 0x30 -> descriptor slot 0x8030. RW identity map. */
    cs->shadow_set(0, SHADOW_RW);
    chk("C0000 RW -> desc slot 0x8030 = present|page0x30 (0x8030)",
        cksim_get_tact(0x8030) == 0x8030u);
    chk("C0000 RW -> protect 0x0006 bit0 clear (writable)",
        (cksim_get_tact(0x06) & 0x0001u) == 0);
    chk("RW enable clears remap 0x0002 bit15 (0x8162->0x0162)",
        (cksim_get_tact(0x02) & 0x8000u) == 0);
    chk("shadow_get(0)==RW", cs->shadow_get(0) == SHADOW_RW);
    cs->shadow_set(0, SHADOW_RO);
    chk("C0000 RO -> protect 0x0006 bit0 set", (cksim_get_tact(0x06) & 0x0001u) != 0);
    chk("shadow_get(0)==RO", cs->shadow_get(0) == SHADOW_RO);
    /* region 11 = EC000 = page 0x3B -> slot 0x803B, protect bit 11. */
    cs->shadow_set(11, SHADOW_RW);
    chk("EC000 RW -> desc slot 0x803B = 0x803B", cksim_get_tact(0x803Bu) == 0x803Bu);
    chk("EC000 RW -> protect 0x0006 bit11 clear", (cksim_get_tact(0x06) & 0x0800u) == 0);
    chk("shadow_get(11)==RW", cs->shadow_get(11) == SHADOW_RW);
    cs->shadow_set(0, SHADOW_DISABLED);
    chk("C0000 disabled -> desc slot 0x8030 = 0 (unmapped)", cksim_get_tact(0x8030u) == 0);
    chk("shadow_get(0)==DISABLED", cs->shadow_get(0) == SHADOW_DISABLED);
    /* absent word bus (no TACT) must not false-match */
    cksim_reset();
    chk("no TACT (word bus floats 0xFFFF) -> not detected", ck286_detect() != &ops_ti_tact83442);

    printf("\n-------------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
