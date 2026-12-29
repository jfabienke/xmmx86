/*============================================================================
 * test_xms_8086.c - host test: the 8088/8086 degenerate path (#69)
 *
 * On an 8088/8086 there is no A20 gate and only 20 address lines, so nothing
 * above 1 MB is reachable -- no HMA, no extended-memory blocks. XMMx86 must
 * stay a *real* XMS manager on such a machine but advertise that limit
 * HONESTLY: GetVersion reports no HMA, RequestHMA is refused, the EMB pool is
 * empty, and AllocEMB fails -- yet UMBs (below 1 MB) still work. The capability
 * gate keys off the CPU-dispatched mover's >1 MB reach (GXFER_F_OVER1MB), NOT
 * the BIOS/CMOS extended-size byte, so a stale/over-reported size cannot make
 * the driver promise memory it cannot address.
 *
 * The contrast block proves the gate is CPU-driven, not a blanket disable: the
 * *same* 4 MB on a 286 IS advertised (HMA present, 4096 KB free).
 *
 * Build: cc -std=c89 -o t xms_core.c xms_a20.c xms_hma.c xms_emb.c xms_umb.c \
 *                         ext_mem.c mm_provider.c ck_io.c gxfer.c test_xms_8086.c
 *============================================================================*/

#include <stdio.h>
#include <string.h>
#include "xms.h"
#include "ext_mem.h"
#include "ck_hal.h"
#include "gxfer.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

/* Invoke the dispatcher with AH=fn and the given BX/DX. */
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

    printf("=== 8088/8086 degenerate path (host) ===\n");

    /* ---- 8086/8088: the BIOS *claims* 4 MB, but the CPU cannot reach it ---- */
    cksim_reset();
    ext_sim_set_kb(4096UL);                 /* CMOS/BIOS reports 4 MB extended  */
    gxfer_test_force_cpu(GXFER_CPU_8086);   /* ...but this is an 8088           */
    xms_driver_init(0u, 8u);                /* HMAMIN 0, 8 handles              */

    printf("\n[version / HMA advertisement]\n");
    r = call(XMS_FN_VERSION, 0, 0);
    check("8086: still XMS 3.0 (AX==0x0300)",   r.ax == 0x0300u);
    check("8086: HMA-exists flag CLEAR in DX",  (r.dx & 1u) == 0u);

    printf("\n[HMA refused]\n");
    r = call(XMS_FN_REQUEST_HMA, 0, XMS_HMA_REQUEST_ALL);
    check("8086: request HMA -> 0x90 not-exist", r.ax == 0 && BL(r) == XMS_ERR_HMA_NOT_EXIST);

    printf("\n[EMB pool empty]\n");
    r = call(XMS_FN_QUERY_FREE, 0, 0);
    check("8086: largest free == 0",            r.ax == 0);
    check("8086: total free == 0",              r.dx == 0);
    check("8086: query free -> 0xA0 no-ext-mem", BL(r) == XMS_ERR_NO_EXT_MEM);
    r = call(XMS_FN_ALLOC, 0, 64u);
    check("8086: alloc 64 KB refused (0xA0)",   r.ax == 0 && BL(r) == XMS_ERR_NO_EXT_MEM);

    printf("\n[UMBs still work -- the point of the path]\n");
    {
        xms_umb_region_t reg;
        reg.seg = 0xD000u; reg.size_para = 0x400u;   /* one 16 KB reclaimed UMB */
        xms_umb_init(&reg, 1);
    }
    r = call(XMS_FN_REQUEST_UMB, 0, 0x0100u);        /* 256 paragraphs = 4 KB */
    check("8086: request UMB -> AX=1",          r.ax == 1 && BL(r) == 0);
    check("8086:   segment in BX == 0xD000",    r.bx == 0xD000u);
    check("8086:   granted paras in DX == 0x100", r.dx == 0x0100u);

    /* ---- contrast: the SAME 4 MB on a 286 IS advertised (gate is CPU-driven) ---- */
    printf("\n[286 contrast: same 4 MB, now honoured]\n");
    cksim_reset();
    ext_sim_set_kb(4096UL);
    gxfer_test_force_cpu(GXFER_CPU_286);
    xms_driver_init(0u, 8u);

    r = call(XMS_FN_VERSION, 0, 0);
    check("286: HMA-exists flag SET in DX",     (r.dx & 1u) == 1u);
    r = call(XMS_FN_QUERY_FREE, 0, 0);
    check("286: largest free == 4032 KB (HMA reserved)", r.ax == 4032u);
    check("286: total free == 4032 KB (HMA reserved)",   r.dx == 4032u);

    printf("\n--------------------------------------------\n");
    printf("8086 degenerate-path host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
