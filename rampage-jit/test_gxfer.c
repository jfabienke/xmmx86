/*============================================================================
 * test_gxfer.c - host verifier for the g_xfer transfer substrate
 *
 * Exercises the deterministic artifact outside the driver path: CPU-dispatch
 * selection + caps, the linear copy over the model memory for the full length
 * matrix (0,1,15,16,255,256,4095,4096,65535,65536,128 KiB), 64 KiB-boundary
 * crossings, constraint enforcement per CPU tier, and the 386 flat GDT bytes.
 *
 * Build: cc -std=c89 -o t gxfer.c test_gxfer.c
 *============================================================================*/

#include <stdio.h>
#include "gxfer.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

static unsigned char patt(uint32_t i)
{
    return (unsigned char)((i * 7u + 0x3Du) & 0xFFu);
}

/* fill src with a position-dependent pattern, dst with filler, copy, verify */
static int copy_ok(uint32_t dst, uint32_t src, uint32_t len)
{
    unsigned char *m = gxfer_test_mem();
    uint32_t i;
    for (i = 0; i < len; i++) { m[src + i] = patt(src + i); m[dst + i] = 0xEE; }
    if (g_xfer_copy_lin(dst, src, len) != 0) return 0;
    for (i = 0; i < len; i++) if (m[dst + i] != patt(src + i)) return 0;
    return 1;
}

static void test_lengths(void)
{
    static const uint32_t L[] = { 0,1,15,16,255,256,4095,4096,65535,65536,131072UL };
    char b[48];
    int i;
    printf("\n[386 tier: length matrix (src 0x800 -> dst 0x40000)]\n");
    gxfer_test_force_cpu(GXFER_CPU_386_PLUS);
    g_xfer_init(0);
    for (i = 0; i < (int)(sizeof L / sizeof L[0]); i++) {
        sprintf(b, "copy len %lu", (unsigned long) L[i]);
        check(b, copy_ok(0x40000UL, 0x800UL, L[i]));
    }
}

static void test_boundaries(void)
{
    printf("\n[64 KiB-boundary crossings]\n");
    gxfer_test_force_cpu(GXFER_CPU_386_PLUS);
    g_xfer_init(0);
    check("src 0x0FFF0 -> dst 0x30010, len 512 (src straddles 64K)", copy_ok(0x30010UL, 0x0FFF0UL, 512UL));
    check("src 0x00000 -> dst 0x40000, len 128 KiB (multi-64K)",     copy_ok(0x40000UL, 0x00000UL, 131072UL));
    check("dst straddles: src 0x01000 -> dst 0x1FFF0, len 256",      copy_ok(0x1FFF0UL, 0x01000UL, 256UL));

    printf("\n[286 tier: same copies via the chunked path]\n");
    gxfer_test_force_cpu(GXFER_CPU_286);
    g_xfer_init(0);
    check("286 src 0x00000 -> dst 0x40000, 128 KiB chunked", copy_ok(0x40000UL, 0x00000UL, 131072UL));
    check("286 boundary straddle len 512",                   copy_ok(0x30010UL, 0x0FFF0UL, 512UL));
}

static void test_dispatch_and_caps(void)
{
    gxfer_caps_t c;
    printf("\n[CPU dispatch + caps]\n");

    gxfer_test_force_cpu(GXFER_CPU_8086); g_xfer_init(&c);
    check("8086 -> segmented", c.cpu == GXFER_CPU_8086 && (c.flags & GXFER_F_OVER1MB) == 0 && (c.flags & GXFER_F_OVER64K));
    check("8086 rejects >1 MB linear", g_xfer_copy_lin(0x100000UL, 0x0UL, 16UL) == -1);

    gxfer_test_force_cpu(GXFER_CPU_286); g_xfer_init(&c);
    check("286 -> loadall, OVER1MB|OVER64K", c.cpu == GXFER_CPU_286 && (c.flags & GXFER_F_OVER1MB) && (c.flags & GXFER_F_OVER64K));

    gxfer_test_force_cpu(GXFER_CPU_386_PLUS); g_xfer_init(&c);
    check("386 -> unreal, OVER1MB|OVER64K", c.cpu == GXFER_CPU_386_PLUS && (c.flags & GXFER_F_OVER1MB) && (c.flags & GXFER_F_OVER64K));
}

static void test_flat_gdt(void)
{
    unsigned char gdt[16];
    int i, nullok = 1;
    printf("\n[386 unreal-mode flat GDT bytes]\n");
    for (i = 0; i < 16; i++) gdt[i] = 0xAA;
    gxfer_build_flat_gdt(gdt);
    for (i = 0; i < 8; i++) if (gdt[i] != 0) nullok = 0;
    check("descriptor [0] is null", nullok);
    check("limit 0-15 == FFFF",       gdt[8] == 0xFF && gdt[9] == 0xFF);
    check("base == 0",                gdt[10] == 0 && gdt[11] == 0 && gdt[12] == 0 && gdt[15] == 0);
    check("access == 0x92 (data RW)", gdt[13] == 0x92);
    check("flags|limithi == 0xCF (G=1,DB=1)", gdt[14] == 0xCF);
}

static void test_self_test(void)
{
    printf("\n[fast-path self-test: round trip enables g_fast]\n");

    gxfer_test_force_cpu(GXFER_CPU_386_PLUS); g_xfer_init(0); g_xfer_set_fast(0);
    check("386 self-test passes",            g_xfer_self_test(0x100000UL) == 1);
    check("386 self-test enabled g_fast",    g_xfer_fast() == 1);

    gxfer_test_force_cpu(GXFER_CPU_286); g_xfer_init(0); g_xfer_set_fast(0);
    check("286 self-test passes",            g_xfer_self_test(0x100000UL) == 1);
    check("286 self-test enabled g_fast",    g_xfer_fast() == 1);

    /* 8086 has no >1 MB mover: self-test must fail and leave the fallback on */
    gxfer_test_force_cpu(GXFER_CPU_8086); g_xfer_init(0); g_xfer_set_fast(0);
    check("8086 self-test fails",            g_xfer_self_test(0x100000UL) == 0);
    check("8086 self-test left g_fast off",  g_xfer_fast() == 0);
}

int main(void)
{
    printf("=== g_xfer transfer substrate (host) ===\n");
    test_dispatch_and_caps();
    test_lengths();
    test_boundaries();
    test_flat_gdt();
    test_self_test();
    printf("\n--------------------------------------------\n");
    printf("g_xfer host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
