/*============================================================================
 * test_umamap.c - Verify the UMA classifier + the scanner->mm->chipset path
 *
 * Builds a simulated UMA (VGA + option ROM, empties, adapter RAM, BIOS),
 * classifies it, checks the map + candidate list (incl. an X= exclude), then
 * registers a NEAT chipset and provisions the candidates via mm_claim_umb -
 * proving the scanner feeds the manager and that excluded blocks are untouched.
 *
 * Host: cc -o test_umamap umamap.c uma_io.c mm_provider.c mm_adapt_chipset.c \
 *           ck286.c ck_io.c test_umamap.c
 *============================================================================*/

#include <stdio.h>
#include "umamap.h"
#include "mm_provider.h"
#include "ck_hal.h"

static int g_pass = 0, g_fail = 0;
static void chk(const char *what, int cond)
{
    if (cond) { printf("  [PASS] %s\n", what); g_pass++; }
    else      { printf("  [FAIL] %s\n", what); g_fail++; }
}

static int in_list(const unsigned int *a, int n, unsigned int v)
{
    int i; for (i = 0; i < n; i++) if (a[i] == v) return 1; return 0;
}

int main(void)
{
    uma_map_t     map;
    unsigned int  cand[UMA_BLOCKS];
    unsigned int  excl[1];
    int           n, i;
    mm_provider_t chip;

    printf("UMA scanner verification\n");
    printf("========================\n\n");

    /* ---- build a representative UMA ---- */
    umasim_reset();
    umasim_set_rom(0xC000, 32);   /* VGA BIOS  -> blocks 8,9   (C0000-C7FFF) */
    umasim_set_rom(0xC800, 16);   /* option ROM-> block 10     (C8000-CBFFF) */
    umasim_set_ram(0xE000, 1);    /* adapter RAM-> block 16    (E0000-E3FFF) */
    /* everything else C/D/E left empty (0xFF, not writable) */

    excl[0] = 0xD000;             /* X=D000-D3FF (force-exclude) */
    uma_scan(&map, excl, 1);

    printf("[classification]\n");
    chk("A000 -> video",        map.cls[0]  == UMA_VIDEO);
    chk("C000 -> optROM (VGA)", map.cls[8]  == UMA_OPTION_ROM);
    chk("C400 -> optROM (VGA)", map.cls[9]  == UMA_OPTION_ROM);
    chk("C800 -> optROM",       map.cls[10] == UMA_OPTION_ROM);
    chk("CC00 -> empty",        map.cls[11] == UMA_EMPTY);
    chk("D000 -> excluded (X=)",map.cls[12] == UMA_EXCLUDED);
    chk("D400 -> empty",        map.cls[13] == UMA_EMPTY);
    chk("E000 -> ram (adapter)",map.cls[16] == UMA_RAM);
    chk("E400 -> empty",        map.cls[17] == UMA_EMPTY);
    chk("F000 -> sysROM",       map.cls[20] == UMA_SYSTEM_ROM);

    printf("\n[candidates]\n");
    n = uma_umb_candidates(&map, cand, UMA_BLOCKS);
    chk("7 empty UMB candidates", n == 7);
    chk("CC00 is a candidate",       in_list(cand, n, 0xCC00));
    chk("D000 NOT a candidate (excluded)", !in_list(cand, n, 0xD000));
    chk("E000 NOT a candidate (adapter RAM)", !in_list(cand, n, 0xE000));

    /* ---- capstone: provision candidates through the manager into a NEAT chipset ---- */
    printf("\n[provision -> NEAT chipset]\n");
    cksim_reset();
    cksim_set_reg_window(0x60, 0x6F);  /* model NEAT's decoded register window */
    chk("autodetect NEAT chipset", mm_chipset_autodetect(&chip) == MM_OK);
    mm_register(&chip);

    for (i = 0; i < n; i++) {
        mm_region_t rr; rr.seg = cand[i]; rr.blocks = 1;
        mm_claim_umb(rr);        /* routes to the chipset (only UMB provider) */
    }

    /* CC00=region3->RB4 bit3 ; D400=region5->RB4 bit5 ; D000 excluded -> bit4 stays clear */
    chk("CC00 claimed: RB4 0x68 bit3 set", (cksim_get_reg(0x68) & 0x08) != 0);
    chk("D400 claimed: RB4 0x68 bit5 set", (cksim_get_reg(0x68) & 0x20) != 0);
    chk("D000 EXCLUDED: RB4 0x68 bit4 CLEAR", (cksim_get_reg(0x68) & 0x10) == 0);
    chk("E400 claimed: RB5 0x69 bit1 set", (cksim_get_reg(0x69) & 0x02) != 0);

    printf("\n------------------------\n");
    printf("result: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
