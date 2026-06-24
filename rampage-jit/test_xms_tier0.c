/*============================================================================
 * test_xms_tier0.c - host conformance for the TIER-0 (8086) tailored build (#77)
 *
 * test_xms_8086.c forces an 8086 CPU on the FULL build and relies on empty-pool
 * runtime state. This test instead links ONLY the tier-0 module set and is
 * compiled with -DXMM_TIER=0, so it proves the *tailored* image: the
 * dispatcher's inline negatives, with xms_emb/xms_hma/ext_mem/gxfer NOT linked
 * at all. The negatives must match the full build's forced-8086 replies exactly.
 *
 * Build: cc -std=c89 -DXMM_TIER=0 -o t \
 *            xms_core.c xms_a20.c xms_umb.c mm_provider.c ck_io.c test_xms_tier0.c
 *============================================================================*/
#include <stdio.h>
#include <string.h>
#include "xms.h"

static int g_pass = 0, g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

static xms_regs_t call(unsigned char fn, unsigned int bx, unsigned int dx)
{
    xms_regs_t r;
    memset(&r, 0, sizeof r);
    r.ax = (unsigned int) fn << 8;
    r.bx = bx;
    r.dx = dx;
    xms_dispatch(&r);
    return r;
}

#define BL(r)  ((unsigned char)((r).bx & 0xFFu))

int main(void)
{
    xms_regs_t r;

    printf("=== tier-0 (8086) tailored build (host) ===\n");
    xms_driver_init(0u, 8u);     /* tier 0: wires only A20 + UMB */

    printf("\n[version / HMA advertisement]\n");
    r = call(XMS_FN_VERSION, 0, 0);
    check("tier0: XMS 3.0 (AX==0x0300)",        r.ax == 0x0300u);
    check("tier0: internal rev (BX==0x0301)",   r.bx == 0x0301u);
    check("tier0: HMA-exists flag CLEAR in DX", (r.dx & 1u) == 0u);

    printf("\n[HMA refused -- xms_hma not linked]\n");
    r = call(XMS_FN_REQUEST_HMA, 0, XMS_HMA_REQUEST_ALL);
    check("tier0: request HMA -> 0x90 not-exist", r.ax == 0 && BL(r) == XMS_ERR_HMA_NOT_EXIST);
    r = call(XMS_FN_RELEASE_HMA, 0, 0);
    check("tier0: release HMA -> 0x93 not-alloc", r.ax == 0 && BL(r) == XMS_ERR_HMA_NOT_ALLOC);

    printf("\n[extended memory absent -- xms_emb not linked]\n");
    r = call(XMS_FN_QUERY_FREE, 0, 0);
    check("tier0: largest free == 0",             r.ax == 0);
    check("tier0: total free == 0",               r.dx == 0);
    check("tier0: query free -> 0xA0 no-ext-mem", BL(r) == XMS_ERR_NO_EXT_MEM);
    r = call(XMS_FN_ALLOC, 0, 64u);
    check("tier0: alloc 64 KB refused (0xA0)",    r.ax == 0 && BL(r) == XMS_ERR_NO_EXT_MEM);
    r = call(XMS_FN_LOCK, 0, 1u);
    check("tier0: lock handle -> 0xA2 invalid",   r.ax == 0 && BL(r) == XMS_ERR_INVALID_HANDLE);
    r = call(XMS_FN_FREE, 0, 1u);
    check("tier0: free handle -> 0xA2 invalid",   r.ax == 0 && BL(r) == XMS_ERR_INVALID_HANDLE);

    printf("\n[UMBs still work -- the point of tier 0]\n");
    {
        xms_umb_region_t reg;
        reg.seg = 0xD000u; reg.size_para = 0x400u;   /* one 16 KB reclaimed UMB */
        xms_umb_init(&reg, 1);
    }
    r = call(XMS_FN_REQUEST_UMB, 0, 0x0100u);        /* 256 paragraphs = 4 KB */
    check("tier0: request UMB -> AX=1",           r.ax == 1 && BL(r) == 0);
    check("tier0:   segment in BX == 0xD000",     r.bx == 0xD000u);
    check("tier0:   granted paras in DX == 0x100", r.dx == 0x0100u);

    printf("\n--------------------------------------------\n");
    printf("tier-0 tailored-build host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
