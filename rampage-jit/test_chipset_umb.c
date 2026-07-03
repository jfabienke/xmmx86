/*============================================================================
 * test_chipset_umb.c - chipset_umb_provision() INIT UMB provisioning
 *
 * Drives the resident-entry provision routine against the umamap host sim (the
 * UMA classification) + the ck286 register sim (a SCAT chipset): checks it
 * shadow-enables the empty blocks, skips live ROM, honors the board-frame
 * exclude, and no-ops with no chipset.
 *============================================================================*/

#include <stdio.h>
#include "umamap.h"
#include "ck_hal.h"

extern unsigned int chipset_umb_provision(unsigned int excl_seg, unsigned int excl_para);

static int g_pass, g_fail;
static void chk(const char *w, int c)
{
    printf("  [%s] %s\n", c ? "PASS" : "FAIL", w);
    if (c) g_pass++; else g_fail++;
}

int main(void)
{
    unsigned int n;

    printf("chipset_umb_provision - INIT shadow-RAM UMB provisioning\n");
    printf("-------------------------------------------------------\n");

    /* --- SCAT chipset; C000 holds an option ROM, F000 the system BIOS, rest empty --- */
    printf("[SCAT: shadow-enable empties, skip ROM]\n");
    umasim_reset();                        /* all blocks empty (open bus) */
    umasim_set_rom(0xC000, 16);            /* option ROM C0000-C3FFF (region 0) */
    umasim_set_rom(0xF000, 64);            /* system BIOS F0000-FFFFF */
    cksim_reset();
    cksim_set_reg(0x40, 0x01);             /* SCAT version @0x40 (live 86Box value) */
    cksim_set_reg(0x48, 0xC0);             /* ROM-enable programmed (corroborates detect) */
    n = chipset_umb_provision(0, 0);       /* no board frame reserved */
    chk("provisioned > 0 blocks", n > 0);
    chk("D000 shadow-enabled (region 4 -> 0x4B bit4)", (cksim_get_reg(0x4B) & 0x10) != 0);
    chk("C000 option ROM NOT shadowed (0x4B bit0 clear)", (cksim_get_reg(0x4B) & 0x01) == 0);

    /* --- board frame at D000 (4 windows) reserved -> D000 skipped, neighbours kept --- */
    printf("\n[board frame D000-DFFF excluded]\n");
    umasim_reset();
    cksim_reset();
    cksim_set_reg(0x40, 0x01);
    cksim_set_reg(0x48, 0xC0);
    chipset_umb_provision(0xD000, 0x1000); /* reserve D000..DFFF (4 * 0x400 paras) */
    chk("D000 EXCLUDED (0x4B bit4 clear)",     (cksim_get_reg(0x4B) & 0x10) == 0);
    chk("DC00 EXCLUDED (0x4B bit7 clear)",     (cksim_get_reg(0x4B) & 0x80) == 0);
    chk("C400 still shadow-enabled (0x4B bit1)", (cksim_get_reg(0x4B) & 0x02) != 0);

    /* --- no chipset -> no-op --- */
    printf("\n[no chipset]\n");
    umasim_reset();
    cksim_reset();                         /* no SCAT/NEAT id */
    chk("no chipset -> 0 blocks", chipset_umb_provision(0, 0) == 0);

    printf("-------------------------------------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
