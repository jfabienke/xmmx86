/*============================================================================
 * shadtest.c - Prove neat_shadow_set controls a live UMA block (DOS/hardware)
 *
 * On 86Box's NEAT the UMA is backed by system-board DRAM (mem_size covers it)
 * AND the NEAT shadow RAM is drawn from the same ram[] array indexed by
 * address - so a block can't be made simultaneously "open" and "shadow-
 * backable" from guest register pokes (carving it open also removes the
 * backing). What IS observable is the shadow overlay's write control:
 *
 *   shadow RW -> region writable (a UMB)
 *   shadow RO -> region write-protected (writes go to the bus, reads from RAM)
 *
 * If RW is writable and RO is not, neat_shadow_set is demonstrably steering
 * the live CS8221 shadow logic (RB1 write-protect + RB4/RB5 enable). Probes
 * D0000 (region 4) and D4000 (region 5). Run with mem_size >= 1024.
 *
 * Build (DOS):  wmake shadtest.exe
 *============================================================================*/

#include <stdio.h>
#include "umamap.h"
#include "mm_provider.h"
#include "ck_hal.h"

static void dump_regs(void)
{
    int r;
    printf("NEAT regs:");
    for (r = 0x64; r <= 0x6F; r++)
        printf(" %02X=%02X", r, legacy_read_22_23((unsigned char) r));
    printf("\n");
}

static void demo(mm_provider_t *chip, unsigned int seg)
{
    mm_region_t r;
    int off, ro, rw;

    r.seg = seg;
    r.blocks = 1;

    chip->block_set(chip, r, MM_MODE_ROM);   /* shadow disabled */
    off = uma_probe_writable(seg);
    chip->block_set(chip, r, MM_MODE_RO);    /* shadow read-only (write-protect) */
    ro  = uma_probe_writable(seg);
    chip->block_set(chip, r, MM_MODE_RW);    /* shadow read-write */
    rw  = uma_probe_writable(seg);

    printf("  %04X: OFF writable=%d | RO writable=%d | RW writable=%d  [%s]\n",
           seg, off, ro, rw, (rw && !ro) ? "shadow controls writes" : "no effect");
}

int main(void)
{
    mm_provider_t chip;

    printf("shadtest - live NEAT shadow write-control (RO vs RW)\n");
    printf("----------------------------------------------------\n");

    if (mm_chipset_autodetect(&chip) != MM_OK) {
        printf("no recognized chipset.\n");
        return 1;
    }
    mm_register(&chip);
    printf("chipset: %s\n", chip.name);
    dump_regs();

    demo(&chip, 0xD000);
    demo(&chip, 0xD400);

    printf("----------------------------------------------------\n");
    printf("RW writable + RO write-protected => neat_shadow_set drives the chip\n");
    return 0;
}
