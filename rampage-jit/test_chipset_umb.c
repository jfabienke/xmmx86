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
extern unsigned int chipset_umb_dma_noncacheable(unsigned long base_kb, unsigned long size_kb);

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
    cksim_set_reg(0x4D, 0x06);             /* DRAM cfg nibble >= 4: shadow can be R/W */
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
    cksim_set_reg(0x4D, 0x06);             /* DRAM cfg nibble >= 4 */
    chipset_umb_provision(0xD000, 0x1000); /* reserve D000..DFFF (4 * 0x400 paras) */
    chk("D000 EXCLUDED (0x4B bit4 clear)",     (cksim_get_reg(0x4B) & 0x10) == 0);
    chk("DC00 EXCLUDED (0x4B bit7 clear)",     (cksim_get_reg(0x4B) & 0x80) == 0);
    chk("C400 still shadow-enabled (0x4B bit1)", (cksim_get_reg(0x4B) & 0x02) != 0);

    /* --- lifted Class B chipset (C&T 82C28x, ports 0x22/0x24): the INIT path
     * detects + shadow-enables it exactly like SCAT, through ck286_detect. --- */
    printf("\n[C&T 82C28x /C=07 (Class B 0x22/0x24): provision empties]\n");
    umasim_reset();
    umasim_set_rom(0xC000, 16);            /* option ROM C0000 (region 0) */
    cksim_reset();
    cksim_set_ports(0x22, 0x24);           /* Class B data port */
    cksim_set_reg(0x11, 0x00);             /* 82C28x detect: reg11 bit3 clear */
    n = chipset_umb_provision(0, 0);
    chk("Class B provisioned > 0 blocks", n > 0);
    chk("D000 shadow-enabled (region4 -> 0x12 bit4)", (cksim_get_reg(0x12) & 0x10) != 0);
    chk("C000 option ROM NOT shadowed (0x12 bit0 clear)", (cksim_get_reg(0x12) & 0x01) == 0);

    /* --- lifted Class C chipset (VLSI SCAMP, ports 0xEC/0xED): C/D 16K window,
     * C0000-based region maps through the field_base offset to the packed reg. --- */
    printf("\n[VLSI SCAMP /C=12 (Class C 0xEC/0xED): provision empties]\n");
    umasim_reset();
    umasim_set_rom(0xC000, 16);            /* option ROM C0000 (region 0 -> field4) */
    cksim_reset();
    cksim_set_ports(0xEC, 0xED);
    cksim_set_reg(0x00, 0xD0);             /* SCAMP signature */
    n = chipset_umb_provision(0, 0);
    chk("SCAMP provisioned > 0 blocks", n > 0);
    chk("D000 enabled (region4 -> field8 -> 0x10 map bit)", (cksim_get_reg(0x10) & 0x01) != 0);
    chk("C000 ROM NOT shadowed (field4 -> 0x0F bit0 clear)", (cksim_get_reg(0x0F) & 0x01) == 0);

    /* --- DMA-buffer non-cacheable marking (the DMANIC=1 consumer): SCAMP marks an
     * extended-memory (>1 MB) XDMABUF reserve NC via chipset_umb_dma_noncacheable.
     * An 8 MB base is impossible for the seg-bounded mm path -- the whole reason
     * this KB-addressed entry point lives in the CHIP blob. --- */
    printf("\n[SCAMP DMA non-cacheable: 8 MB XDMABUF reserve]\n");
    cksim_reset();
    cksim_set_ports(0xEC, 0xED);
    cksim_set_reg(0x00, 0xD0);             /* SCAMP signature */
    chk("mark 8 MB / 256 KB NC -> 1", chipset_umb_dma_noncacheable(8192UL, 256UL) == 1);
    chk("  base reg 0x0D = 8192/64 = 128 (>1 MB, seg path can't express)", cksim_get_reg(0x0D) == 128);
    chk("  size reg 0x0E = 256/64 = 4", cksim_get_reg(0x0E) == 4);

    /* SCAT now also has NC (boundary reg 0x1C, 64 KB units): the general blob path
     * detects it and programs the boundary = base (15 MB here -> 0x1C = 240). */
    printf("\n[SCAT DMA non-cacheable: boundary @0x1C]\n");
    cksim_reset();
    cksim_set_reg(0x40, 0x01); cksim_set_reg(0x48, 0xC0); cksim_set_reg(0x4D, 0x06);
    chk("SCAT DMA-NC -> 1 (boundary marked)", chipset_umb_dma_noncacheable(15360UL, 64UL) == 1);
    chk("  boundary reg 0x1C = 15360/64 = 240", cksim_get_reg(0x1C) == 240);

    /* a machine with NO recognised chipset -> best-effort no-op, returns 0 */
    printf("\n[no NC-capable chipset: DMA-NC no-op]\n");
    cksim_reset();                            /* empty bus -> ck286_detect == 0 */
    chk("no chipset -> DMA-NC returns 0", chipset_umb_dma_noncacheable(15360UL, 64UL) == 0);

    /* --- SCAT with too little DRAM (0x4D nibble < 4): shadow can't be R/W, so
     * scat_shadow_set refuses and NO blocks are provisioned (matches scat.c: the
     * chipset force-disables shadow val when 0x4D low nibble < 4). --- */
    printf("\n[SCAT low DRAM 0x4D=0x02: shadow not backable -> 0 blocks]\n");
    umasim_reset();
    cksim_reset();
    cksim_set_reg(0x40, 0x01);
    cksim_set_reg(0x48, 0xC0);
    cksim_set_reg(0x4D, 0x02);             /* nibble 2 < 4 -> no writable shadow */
    chk("low-DRAM SCAT -> 0 blocks", chipset_umb_provision(0, 0) == 0);

    /* --- no chipset -> no-op --- */
    printf("\n[no chipset]\n");
    umasim_reset();
    cksim_reset();                         /* no SCAT/NEAT id */
    chk("no chipset -> 0 blocks", chipset_umb_provision(0, 0) == 0);

    printf("-------------------------------------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
