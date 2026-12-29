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
    unsigned long span = (M_HI > M_LO) ? (M_HI - M_LO) : 0UL;
    unsigned long rel;
    if (span == 0UL || phys < M_LO) return 0;
    if (phys + 1UL < M_HI) {
        rel = phys - M_LO;
    } else if (M_ALIAS && phys >= M_HI) {
        rel = (phys - M_LO) % span;
    } else {
        return 0;
    }
    if (span <= sizeof(g_ram)) {
        *idx = rel;
        return 1;
    }
    /* Sparse slot for >1.5 MB aliasing tests: 2 bytes per 64 KB block (unique up to 50 GB) */
    *idx = ((rel >> 16) * 2UL) + (rel & 1UL);
    return (*idx + 1UL < sizeof(g_ram)) ? 1 : 0;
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

    /* size-aliasing 4 MB board (block 64 wraps onto block 0): must NOT report 8 MB */
    board(1024UL, 1024UL + 4096UL, 1);
    check("aliasing 4 MB board -> 4096 (not 8192)",
          cache_probe_extent(1024UL, 8192UL) == 4096UL);

    /* no RAM at the base -> no board */
    board(2048UL, 4096UL, 0);
    check("no RAM at base -> 0",          cache_probe_extent(1024UL, 512UL) == 0UL);

    /* board larger than the search bound -> capped at the bound */
    board(1024UL, 1536UL, 0);
    check("board > bound -> capped at 256", cache_probe_extent(1024UL, 256UL) == 256UL);

    /* exact one-block board */
    board(1024UL, 1088UL, 0);
    check("one 64 KB block -> 64",        cache_probe_extent(1024UL, 512UL) == 64UL);

    /*--- speed classification (cache_classify) ---------------------------*
     * slope_fast = tf_big - tf_small, slope_board = tb_big - tb_small;
     * ratio_x256 = slope_board*256 / slope_fast. */
    {
        unsigned int  r;
        unsigned char c;

        /* equal slopes (board == fast speed) -> 256x -> COMPARABLE */
        c = cache_classify(100, 200, 100, 200, &r);
        check("equal slopes -> COMPARABLE", c == SPEED_COMPARABLE);
        check("equal slopes -> ratio 256",  r == 256);

        /* board slope 1.5x fast (100 vs 150) -> 384x -> SLOW */
        c = cache_classify(100, 200, 100, 250, &r);
        check("1.5x board -> SLOW",          c == SPEED_SLOW && r == 384);

        /* board slope 3x fast (100 vs 300) -> 768x -> VERYSLOW */
        c = cache_classify(100, 200, 100, 400, &r);
        check("3x board -> VERYSLOW",        c == SPEED_VERYSLOW && r == 768);

        /* ratio exactly 320 (the COMPARABLE/SLOW boundary) -> SLOW */
        c = cache_classify(0, 256, 0, 320, &r);
        check("ratio==320 boundary -> SLOW", c == SPEED_SLOW && r == 320);

        /* fast slope below CACHE_SLOPE_MIN (timer too coarse) -> UNKNOWN, ratio 0 */
        c = cache_classify(410, 412, 410, 460, &r);
        check("coarse slope -> UNKNOWN",     c == SPEED_UNKNOWN && r == 0);

        /* exactly at CACHE_SLOPE_MIN resolves (slope_fast == 16) */
        c = cache_classify(0, 16, 0, 16, &r);
        check("slope==MIN resolves",         c == SPEED_COMPARABLE && r == 256);

        /* board faster than fast (negative board slope) clamps to ratio 0 */
        c = cache_classify(100, 200, 200, 150, &r);
        check("board faster -> ratio 0",     c == SPEED_COMPARABLE && r == 0);
    }

    printf("\n--------------------------------------------\n");
    printf("RAM-board probe host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
