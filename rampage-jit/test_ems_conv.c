/*============================================================================
 * test_ems_conv.c - equivalence test for the ems_conv copy port
 *
 * The target ems_conv_read/write were ported from a far byte-loop to a
 * `rep movsw` + odd-tail `movsb` primitive (#pragma aux, ems_conv.c). That asm
 * can only run under Watcom/DOS, but its CONTRACT -- "copy exactly n bytes,
 * words first then the odd trailing byte, identical to the byte loop, with no
 * overrun" -- is portable and is what this test pins down:
 *
 *   (1) word_copy() mirrors the asm's algorithm (floor(n/2) words + odd byte) in
 *       portable C; we assert it is byte-for-byte identical to the original
 *       byte loop (ref_copy) for every length 0..600 and every src/dst
 *       alignment, and that it never writes the guard byte at index n.
 *   (2) the actual ems_conv_read/write are exercised as a write->read round-trip
 *       (host build = the sim, target = the asm) and must round-trip byte-exact.
 *
 * Build: cc -std=c89 -o t ems_core.c ems_move.c ems_conv.c test_ems_conv.c
 *============================================================================*/

#include <stdio.h>
#include "ems.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

#define CAP 600

static unsigned char src[CAP + 8];
static unsigned char refb[CAP + 8];
static unsigned char fastb[CAP + 8];
static unsigned char chk[CAP + 8];

/* the original implementation: far byte-at-a-time (here on near buffers) */
static void ref_copy(unsigned char *d, const unsigned char *s, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++) d[i] = s[i];
}

/* the algorithm the target asm implements: floor(n/2) words, then an odd byte */
static void word_copy(unsigned char *d, const unsigned char *s, unsigned int n)
{
    unsigned int w = n >> 1;
    unsigned int i;
    for (i = 0; i < w; i++) { d[2u * i] = s[2u * i]; d[2u * i + 1u] = s[2u * i + 1u]; }
    if (n & 1u) d[n - 1u] = s[n - 1u];
}

int main(void)
{
    unsigned int n, sa, da, j;
    int    algo_ok  = 1, rt_ok = 1;
    long   fail_n   = -1;             /* first algorithm failure (for the report) */

    printf("=== ems_conv copy equivalence (host) ===\n\n");

    for (j = 0; j < sizeof src; j++) src[j] = (unsigned char)(j * 7u + 3u);

    /* (1) word_copy (asm mirror) must equal the byte loop for every length and
     *     every src/dst alignment, and leave the guard byte at index n intact. */
    for (sa = 0; sa < 2u; sa++) {
        for (da = 0; da < 2u; da++) {
            for (n = 0; n <= CAP; n++) {
                for (j = 0; j < sizeof refb; j++) { refb[j] = 0xCC; fastb[j] = 0xCC; }
                ref_copy(refb + da,  src + sa, n);
                word_copy(fastb + da, src + sa, n);
                for (j = 0; j < n; j++) {
                    if (fastb[da + j] != refb[da + j] || fastb[da + j] != src[sa + j]) {
                        algo_ok = 0; if (fail_n < 0) fail_n = (long)n;
                    }
                }
                if (fastb[da + n] != 0xCC) {     /* overrun: wrote past n */
                    algo_ok = 0; if (fail_n < 0) fail_n = (long)n;
                }
            }
        }
    }
    check("words+odd-byte == byte loop (n 0..600, all alignments, no overrun)", algo_ok);
    if (!algo_ok) printf("        first divergence at n=%ld\n", fail_n);

    /* (2) the real ems_conv_read/write round-trip byte-exact, incl odd lengths */
    ems_conv_host_reset();
    for (n = 0; n <= 520u; n++) {
        for (j = 0; j < sizeof chk; j++) chk[j] = 0xEE;
        ems_conv_write(0x2000u, 0u, src, n);
        ems_conv_read(0x2000u, 0u, chk, n);
        for (j = 0; j < n; j++) if (chk[j] != src[j]) rt_ok = 0;
        if (chk[n] != 0xEE) rt_ok = 0;           /* read stored no extra byte */
    }
    check("ems_conv write->read round-trip byte-exact (n 0..520)", rt_ok);

    /* (3) explicit odd-length spot checks (the rep-movsw tail is the bug surface) */
    {
        int spot = 1;
        unsigned int lens[6]; lens[0]=1u; lens[1]=3u; lens[2]=15u; lens[3]=17u; lens[4]=31u; lens[5]=255u;
        for (j = 0; j < 6u; j++) {
            unsigned int m = lens[j], k;
            for (k = 0; k < sizeof fastb; k++) fastb[k] = 0xCC;
            word_copy(fastb, src, m);
            for (k = 0; k < m; k++) if (fastb[k] != src[k]) spot = 0;
            if (fastb[m] != 0xCC) spot = 0;
        }
        check("odd lengths {1,3,15,17,31,255} exact, tail untouched", spot);
    }

    printf("\n--------------------------------------------\n");
    printf("ems_conv equivalence tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
