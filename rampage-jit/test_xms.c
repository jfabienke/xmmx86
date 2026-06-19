/*============================================================================
 * test_xms.c - host conformance test: XMS A20 reference counting + HMA
 *
 * Validates the A20 manager's local/global nesting, the 0x94 "A20 still
 * enabled" semantics, and that Query A20 (07h) reports the PHYSICAL line (not
 * the reference count); plus HMA request/release and /HMAMIN arbitration.
 * Drives the ck_io.c host port simulation (fast A20 = port 92h, KBC = the 8042
 * output port).
 *
 * Build: cc -std=c89 -o t xms_a20.c xms_hma.c mm_provider.c ck_io.c test_xms.c
 *============================================================================*/

#include <stdio.h>
#include "xms.h"
#include "ck_hal.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

static void test_a20_refcount_fast(void)
{
    unsigned char err = 0;
    printf("\n[A20 reference counting -- fast A20 / port 92h]\n");
    cksim_reset();
    xms_a20_reset();
    xms_a20_select(XMS_A20_FAST);

    check("line starts disabled",                 xms_a20_query() == 0);

    check("local enable #1 ok",                   xms_a20_local_enable(&err) && err == 0);
    check("  -> line physically on",              xms_a20_query() == 1);
    check("  -> count == 1",                       xms_a20_local_count() == 1);

    check("local enable #2 ok",                   xms_a20_local_enable(&err));
    check("  -> count == 2",                       xms_a20_local_count() == 2);

    check("local disable (2->1) ok",              xms_a20_local_disable(&err));
    check("  -> still on (nested)",               xms_a20_query() == 1);
    check("  -> count == 1",                       xms_a20_local_count() == 1);

    check("local disable (1->0) ok",              xms_a20_local_disable(&err));
    check("  -> line physically off",             xms_a20_query() == 0);
    check("  -> count == 0",                       xms_a20_local_count() == 0);

    check("underflow disable stays at 0",         xms_a20_local_disable(&err) && xms_a20_local_count() == 0);
}

static void test_a20_global_vs_local(void)
{
    unsigned char err = 0;
    printf("\n[A20 global vs local interaction]\n");
    cksim_reset();
    xms_a20_reset();
    xms_a20_select(XMS_A20_FAST);

    check("global enable ok",                     xms_a20_global_enable(&err) && err == 0);
    check("  -> line on",                         xms_a20_query() == 1);

    check("local enable atop global ok",          xms_a20_local_enable(&err));
    check("local disable -> still on (global)",   xms_a20_local_disable(&err) && xms_a20_query() == 1);

    /* global disable while a local enable is outstanding -> 0x94, stays on */
    xms_a20_local_enable(&err);
    err = 0;
    check("global disable blocked (0x94)",        xms_a20_global_disable(&err) == 0 && err == XMS_ERR_A20_STILL_ENABLED);
    check("  -> line remains on",                 xms_a20_query() == 1);

    check("drop the outstanding local enable",    xms_a20_local_disable(&err));
    check("global disable now ok",                xms_a20_global_disable(&err) && xms_a20_query() == 0);
}

static void test_a20_query_is_physical(void)
{
    unsigned char err = 0;
    printf("\n[Query A20 reports the physical line, not the count]\n");
    cksim_reset();
    xms_a20_reset();
    xms_a20_select(XMS_A20_FAST);

    xms_a20_local_enable(&err);
    xms_a20_local_enable(&err);
    check("count == 2 with line on",              xms_a20_local_count() == 2 && xms_a20_query() == 1);

    /* Something external forces the physical line off (port-92h bit1 cleared)
     * behind the manager's back. 07h must report OFF even though count == 2. */
    cksim_set_p92(0x00);
    check("07h reports physical OFF despite count==2",
                                                  xms_a20_query() == 0 && xms_a20_local_count() == 2);
}

static void test_a20_kbc(void)
{
    unsigned char err = 0;
    printf("\n[A20 via the 8042 keyboard controller]\n");
    cksim_reset();
    xms_a20_reset();
    xms_a20_select(XMS_A20_KBC);

    check("KBC line starts disabled",             xms_a20_query() == 0);
    check("KBC local enable ok",                  xms_a20_local_enable(&err) && err == 0);
    check("  -> 8042 output-port A20 bit set",    (cksim_get_kbc_out() & 0x02) != 0);
    check("  -> reset bit kept deasserted",       (cksim_get_kbc_out() & 0x01) != 0);
    check("  -> query on",                        xms_a20_query() == 1);
    check("KBC local disable ok",                 xms_a20_local_disable(&err));
    check("  -> query off",                       xms_a20_query() == 0);
    check("  -> reset bit still deasserted",      (cksim_get_kbc_out() & 0x01) != 0);
}

static void test_hma(void)
{
    unsigned char err;
    printf("\n[HMA request/release + /HMAMIN arbitration]\n");

    /* HMAMIN = 16 KB: a small application loses, a large one (or a TSR) wins. */
    xms_hma_init(16u, 1 /* exists */);
    check("HMA exists",                           xms_hma_exists() == 1);
    check("HMA size == 65520",                    xms_hma_size() == 0xFFF0u);

    err = 0;
    check("small app (<HMAMIN) denied 0x92",      xms_hma_request(8u * 1024u, &err) == 0 && err == XMS_ERR_HMAMIN);
    check("  -> HMA still free",                  xms_hma_in_use() == 0);

    err = 0;
    check("large app (>=HMAMIN) granted",         xms_hma_request(32u * 1024u, &err) == 1 && err == 0);
    check("  -> HMA in use",                      xms_hma_in_use() == 1);

    err = 0;
    check("second request denied 0x91",           xms_hma_request(32u * 1024u, &err) == 0 && err == XMS_ERR_HMA_IN_USE);

    err = 0;
    check("release ok",                           xms_hma_release(&err) == 1 && err == 0);
    err = 0;
    check("double release denied 0x93",           xms_hma_release(&err) == 0 && err == XMS_ERR_HMA_NOT_ALLOC);

    err = 0;
    check("TSR request (DX=FFFFh) bypasses HMAMIN", xms_hma_request(XMS_HMA_REQUEST_ALL, &err) == 1 && err == 0);
    xms_hma_release(&err);

    /* No HMA on this machine -> every request is 0x90. */
    xms_hma_init(0u, 0 /* not present */);
    err = 0;
    check("request with no HMA denied 0x90",      xms_hma_request(XMS_HMA_REQUEST_ALL, &err) == 0 && err == XMS_ERR_HMA_NOT_EXIST);
}

static void test_version(void)
{
    unsigned int ver = 0, rev = 0;
    int hma = -1;
    printf("\n[Get XMS Version]\n");
    xms_hma_init(0u, 1);
    xms_get_version(&ver, &rev, &hma);
    check("version == 0x0300 (XMS 3.0)",          ver == 0x0300u);
    check("internal revision reported",           rev == XMS_INTERNAL_REV);
    check("HMA-exists flag set",                  hma == 1);
}

int main(void)
{
    printf("=== XMS A20 + HMA conformance (host) ===\n");
    test_a20_refcount_fast();
    test_a20_global_vs_local();
    test_a20_query_is_physical();
    test_a20_kbc();
    test_hma();
    test_version();
    printf("\n--------------------------------------------\n");
    printf("XMS host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
