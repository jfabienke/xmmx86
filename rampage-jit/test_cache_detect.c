/*============================================================================
 * test_cache_detect.c - host test: extended-board probe (RAM-board caching)
 *
 * Drives cache_probe_extent against an injected bounded-board model: RAM in a
 * linear range, open bus (0xFFFF) beyond, or an optional size-alias wrap. Proves
 * the probe sizes a floating board, stops at the wrap of an aliasing board,
 * rejects "no board," and caps at the search bound -- the bd_count_pages
 * discipline applied to linear memory.
 *
 * Build: cc -std=c89 -o t cache_detect.c test_cache_detect.c
 *============================================================================*/
#include <stdio.h>
#include "cache_detect.h"

static int g_pass = 0, g_fail = 0;
static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

/*--- injected bounded-board model -------------------------------------------*
 * Board RAM occupies [M_LO, M_HI) (linear bytes). A read outside returns open
 * bus (0xFFFF) unless M_ALIAS, in which case a high address wraps modulo the
 * board size onto the low RAM (a size-aliasing board). */
static unsigned long M_LO, M_HI;
static int           M_ALIAS;
static unsigned char g_ram[1600UL * 1024UL];   /* covers the test address range */

static int map_phys(unsigned long phys, unsigned long *idx)
{
    if (phys + 1UL < M_HI && phys >= M_LO) { *idx = phys; return 1; }
    if (M_ALIAS && phys >= M_HI) {
        *idx = M_LO + ((phys - M_LO) % (M_HI - M_LO));
        return 1;
    }
    return 0;
}

unsigned int cache_mem_read16(unsigned long phys)
{
    unsigned long a;
    if (!map_phys(phys, &a)) return 0xFFFFu;            /* open bus */
    return (unsigned int) g_ram[a] | ((unsigned int) g_ram[a + 1] << 8);
}
void cache_mem_write16(unsigned long phys, unsigned int val)
{
    unsigned long a;
    if (!map_phys(phys, &a)) return;                    /* writes to open bus vanish */
    g_ram[a]     = (unsigned char)(val & 0xFFu);
    g_ram[a + 1] = (unsigned char)((val >> 8) & 0xFFu);
}

static void board(unsigned long lo_kb, unsigned long hi_kb, int alias)
{
    M_LO = lo_kb * 1024UL; M_HI = hi_kb * 1024UL; M_ALIAS = alias;
}

int main(void)
{
    printf("=== RAM-board extended-extent probe (host) ===\n\n");

    /* floating board: 256 KB at 1024 KB, open bus beyond -> sized exactly */
    board(1024UL, 1280UL, 0);
    check("floating 256 KB board -> 256", cache_probe_extent(1024UL, 512UL) == 256UL);

    /* size-aliasing board: 128 KB that wraps -> the anchor re-read catches it */
    board(1024UL, 1152UL, 1);
    check("aliasing 128 KB board -> 128", cache_probe_extent(1024UL, 512UL) == 128UL);

    /* no RAM at the base -> no board */
    board(2048UL, 4096UL, 0);
    check("no RAM at base -> 0",          cache_probe_extent(1024UL, 512UL) == 0UL);

    /* board larger than the search bound -> capped at the bound */
    board(1024UL, 1536UL, 0);
    check("board > bound -> capped at 256", cache_probe_extent(1024UL, 256UL) == 256UL);

    /* exact one-block board */
    board(1024UL, 1088UL, 0);
    check("one 64 KB block -> 64",        cache_probe_extent(1024UL, 512UL) == 64UL);

    printf("\n--------------------------------------------\n");
    printf("RAM-board probe host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
