/*============================================================================
 * test_xms_umb.c - host test: XMS UMB allocator (fn 10h-12h)
 *
 * Seeds the allocator with synthetic UMA regions and exercises request/release/
 * realloc, free-extent coalescing (adjacent blocks merge), the 0xB0 (smaller
 * available, returns largest) and 0xB1 (no UMBs) / 0xB2 (bad segment) paths.
 *
 * Build: cc -std=c89 -o t xms_umb.c test_xms_umb.c
 *============================================================================*/

#include <stdio.h>
#include "xms.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

int main(void)
{
    xms_umb_region_t regs[2];
    unsigned int     seg, actual, seg2;
    unsigned char    err;

    printf("=== XMS UMB allocator (host) ===\n\n");

    /* two adjacent 16 KB blocks should coalesce into one 0x800 extent */
    regs[0].seg = 0xD000u; regs[0].size_para = 0x400u;
    regs[1].seg = 0xD400u; regs[1].size_para = 0x400u;
    xms_umb_init(regs, 2);
    check("adjacent blocks coalesce: largest == 0x800", xms_umb_largest() == 0x800u);

    err = 1; check("request 0x200 ok",          xms_umb_request(0x200u, &seg, &actual, &err) && err == 0);
    check("  segment == 0xD000",                seg == 0xD000u);
    check("  actual == 0x200",                  actual == 0x200u);
    check("  largest now 0x600",                xms_umb_largest() == 0x600u);

    err = 1; check("request 0x100 ok",          xms_umb_request(0x100u, &seg2, &actual, &err));
    check("  segment == 0xD200",                seg2 == 0xD200u);

    err = 0; check("oversize request -> 0xB0",  xms_umb_request(0xFFFFu, &seg, &actual, &err) == 0 && err == XMS_ERR_UMB_SMALLER);
    check("  actual == largest available",      actual == xms_umb_largest());

    err = 1; check("release 0xD000 ok",         xms_umb_release(0xD000u, &err));
    err = 0; check("release bad seg -> 0xB2",   xms_umb_release(0x1234u, &err) == 0 && err == XMS_ERR_UMB_SEG);

    err = 1; check("grow seg2 in place ok",     xms_umb_realloc(0xD200u, 0x300u, &err) && err == 0);
    err = 1; check("shrink seg2 ok",            xms_umb_realloc(0xD200u, 0x080u, &err));

    xms_umb_init(0, 0);
    err = 0; check("empty pool request -> 0xB1", xms_umb_request(0x10u, &seg, &actual, &err) == 0 && err == XMS_ERR_NO_UMB);

    printf("\n--------------------------------------------\n");
    printf("XMS UMB host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
