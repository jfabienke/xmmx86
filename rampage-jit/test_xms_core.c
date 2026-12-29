/*============================================================================
 * test_xms_core.c - host test: XMS dispatcher (register marshalling)
 *
 * Drives the whole XMM through xms_dispatch()'s register block -- the same path
 * the resident asm entry point will use -- exercising version, A20, HMA, and
 * the EMB functions end-to-end, and confirming the XMS calling convention
 * (AX=1 ok / AX=0 + BL=error; query values in AX; Lock's DX:BX linear; Info's
 * BH/BL). This is the first full integration of the A20/HMA/EMB managers.
 *
 * Build: cc -std=c89 -o t xms_core.c xms_a20.c xms_hma.c xms_emb.c \
 *                         ext_mem.c mm_provider.c ck_io.c test_xms_core.c
 *============================================================================*/

#include <stdio.h>
#include <string.h>
#include "xms.h"
#include "ext_mem.h"
#include "ck_hal.h"
#ifdef DMA_NIC
#include "gxfer.h"
#include "dma.h"
#endif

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
#define BH(r)  ((unsigned char)(((r).bx >> 8) & 0xFFu))

int main(void)
{
    xms_regs_t r;
    unsigned int h1, h2;

    printf("=== XMS dispatcher integration (host) ===\n");

    cksim_reset();
    ext_sim_set_kb(4096UL);                 /* 4 MB extended memory */
    xms_driver_init(0u, 8u);                /* HMAMIN 0, 8 handles  */

    printf("\n[install check + version]\n");
    check("install check -> 0x80",          xms_install_check() == 0x80);
    r = call(XMS_FN_VERSION, 0, 0);
    check("version AX == 0x0300",           r.ax == 0x0300u);
    check("internal revision in BX",        r.bx == XMS_INTERNAL_REV);
    check("HMA-exists flag in DX",          (r.dx & 1u) == 1u);

    printf("\n[A20 via dispatcher]\n");
    r = call(XMS_FN_QUERY_A20, 0, 0);
    check("query A20 -> disabled",          r.ax == 0);
    r = call(XMS_FN_LOCAL_ENABLE, 0, 0);
    check("local enable -> AX=1",           r.ax == 1 && BL(r) == 0);
    r = call(XMS_FN_QUERY_A20, 0, 0);
    check("query A20 -> enabled",           r.ax == 1);
    r = call(XMS_FN_LOCAL_DISABLE, 0, 0);
    check("local disable -> AX=1",          r.ax == 1);
    r = call(XMS_FN_QUERY_A20, 0, 0);
    check("query A20 -> disabled again",    r.ax == 0);

    printf("\n[HMA via dispatcher]\n");
    r = call(XMS_FN_REQUEST_HMA, 0, XMS_HMA_REQUEST_ALL);
    check("request HMA -> AX=1",            r.ax == 1 && BL(r) == 0);
    r = call(XMS_FN_REQUEST_HMA, 0, XMS_HMA_REQUEST_ALL);
    check("re-request -> 0x91 in use",      r.ax == 0 && BL(r) == XMS_ERR_HMA_IN_USE);
    r = call(XMS_FN_RELEASE_HMA, 0, 0);
    check("release HMA -> AX=1",            r.ax == 1);

    printf("\n[EMB via dispatcher]\n");
    r = call(XMS_FN_QUERY_FREE, 0, 0);
    /* 64 KB HMA (1024..1088 KB) is reserved from the 4096 KB extended pool -> 4032 KB free
     * (under -DDMA_NIC on host, 5 MB top is outside 1.5 MB model -> open bus -> Layer-2 guard skips carve!) */
    check("query free: largest 4032 KB (HMA reserved)", r.ax == 4032u);
    check("query free: total 4032 KB (HMA reserved)",   r.dx == 4032u);

    r = call(XMS_FN_ALLOC, 0, 64u);         /* allocate 64 KB */
    check("alloc 64 KB -> AX=1",            r.ax == 1 && BL(r) == 0);
    h1 = r.dx;
    check("  handle returned in DX",        h1 == 1u);

    r = call(XMS_FN_LOCK, 0, h1);
    check("lock -> AX=1",                   r.ax == 1);
    check("  DX:BX linear == 0x00110000 (above HMA)", r.dx == 0x0011u && r.bx == 0x0000u);

    r = call(XMS_FN_GET_INFO, 0, h1);
    check("info -> AX=1",                   r.ax == 1);
    check("  BH lock count == 1",           BH(r) == 1);
    check("  BL free handles == 7",         BL(r) == 7);
    check("  DX size == 64 KB",             r.dx == 64u);

    r = call(XMS_FN_UNLOCK, 0, h1);
    check("unlock -> AX=1",                 r.ax == 1);

    /* move handle1 -> handle2 through the dispatcher (DS:SI staged via host hook) */
    r = call(XMS_FN_ALLOC, 0, 64u);
    h2 = r.dx;
    {
        xms_move_t m;
        unsigned char *ext = xms_host_ext();
        int i, ok;
        for (i = 0; i < 32; i++) ext[i] = (unsigned char)(0x5A + i);
        m.length = 32; m.src_handle = h1; m.src_offset = 0; m.dst_handle = h2; m.dst_offset = 0;
        xms_test_set_move(&m);
        r = call(XMS_FN_MOVE, 0, 0);
        check("move via dispatcher -> AX=1", r.ax == 1 && BL(r) == 0);
        ok = 1; for (i = 0; i < 32; i++) if (ext[65536 + i] != (unsigned char)(0x5A + i)) ok = 0;
        check("  bytes transferred",         ok);
    }

    r = call(XMS_FN_FREE, 0, h1);
    check("free h1 -> AX=1",                r.ax == 1);
    r = call(XMS_FN_FREE, 0, 999u);
    check("free bad handle -> 0xA2",        r.ax == 0 && BL(r) == XMS_ERR_INVALID_HANDLE);

    printf("\n[UMB via dispatcher]\n");
    {
        xms_umb_region_t reg;
        reg.seg = 0xD000u; reg.size_para = 0x400u;    /* one reclaimed 16 KB block */
        xms_umb_init(&reg, 1);
    }
    r = call(XMS_FN_REQUEST_UMB, 0, 0x0100u);         /* request 256 paragraphs (4 KB) */
    check("request UMB -> AX=1",            r.ax == 1 && BL(r) == 0);
    check("  segment in BX == 0xD000",      r.bx == 0xD000u);
    check("  granted paras in DX == 0x100", r.dx == 0x0100u);
    /* Realloc UMB success preserves DX (seg) and returns BL == 0 */
    r = call(XMS_FN_REALLOC_UMB, 0x0200u, 0xD000u);
    check("realloc UMB grow -> AX=1, BL=0, DX=0xD000 preserved",
          r.ax == 1 && BL(r) == 0 && r.dx == 0xD000u);
    /* Realloc UMB past available -> 0xB0 with DX == max in-place size (0x0400) */
    r = call(XMS_FN_REALLOC_UMB, 0x0800u, 0xD000u);
    check("oversize realloc UMB -> 0xB0 + max DX",
          r.ax == 0 && BL(r) == XMS_ERR_UMB_SMALLER && r.dx == 0x0400u);
    {
        unsigned int umb_seg = 0xD000u;
        r = call(XMS_FN_RELEASE_UMB, 0, umb_seg);
        check("release UMB -> AX=1",        r.ax == 1);
    }
    r = call(XMS_FN_REQUEST_UMB, 0, 0x9999u);         /* larger than available */
    check("oversize UMB -> 0xB0 + largest", r.ax == 0 && BL(r) == XMS_ERR_UMB_SMALLER && r.dx == 0x0400u);

    printf("\n[unimplemented function]\n");
    r = call(XMS_FN_QUERY_FREE_ANY, 0, 0);            /* 3.0 super-fn, not wired */
    check("super-fn 88h -> 0x80",           r.ax == 0 && BL(r) == XMS_ERR_NOT_IMPL);

#ifdef DMA_NIC
    printf("\n[DMA_NIC Layer-2 DRAM reserve inside 1.5 MB model]\n");
    cksim_reset();
    ext_sim_set_kb(384UL);                  /* 1024..1408 KB: wholly inside host model DRAM */
    gxfer_test_force_cpu(GXFER_CPU_386_PLUS);
    xms_driver_init(0u, 8u);
    r = call(XMS_FN_QUERY_FREE, 0, 0);
    check("DMA_NIC: 384 - 64 HMA - 128 XDMABUF == 192 KB XMS free", r.ax == 192u && r.dx == 192u);
    check("DMA_NIC: XDMABUF pool reserved (128 KB)", dma_pool_free() == 128UL * 1024UL);

    printf("\n[DMA_NIC Layer-2A 15-16 MB aperture guard (N4)]\n");
    /* 386+ ceiling just above 16 MiB (16,385 KiB) with unverified 15-16 MiB aperture */
    cksim_reset();
    ext_sim_set_kb(15361UL);                /* 1024..16385 KB */
    gxfer_test_force_cpu(GXFER_CPU_386_PLUS);
    xms_driver_init(0u, 8u);
    r = call(XMS_FN_QUERY_FREE, 0, 0);
    check("DMA_NIC N4: 386+ 16385 KB ceiling clamps below 15 MB (14272 KB)", r.ax == 14272u && r.dx == 14272u);
    check("DMA_NIC N4: no unverified XDMABUF carved", dma_pool_free() == 0UL);

    /* 386+ 32 MiB CMOS fallback with unverified 15-16 MiB aperture */
    cksim_reset();
    ext_sim_set_kb(31744UL);                /* 1024..32768 KB */
    gxfer_test_force_cpu(GXFER_CPU_386_PLUS);
    xms_driver_init(0u, 8u);
    r = call(XMS_FN_QUERY_FREE, 0, 0);
    check("DMA_NIC N4: 386+ 32 MB ceiling clamps below 15 MB (14272 KB)", r.ax == 14272u && r.dx == 14272u);
    check("DMA_NIC N4: no unverified XDMABUF carved (32 MB)", dma_pool_free() == 0UL);

    /* 286 16 MiB with unverified 15-16 MiB aperture */
    cksim_reset();
    ext_sim_set_kb(15360UL);                /* 1024..16384 KB */
    gxfer_test_force_cpu(GXFER_CPU_286);
    xms_driver_init(0u, 8u);
    r = call(XMS_FN_QUERY_FREE, 0, 0);
    check("DMA_NIC N4: 286 16 MB unverified aperture clamps below 15 MB (14272 KB)", r.ax == 14272u && r.dx == 14272u);
    check("DMA_NIC N4: 286 no unverified XDMABUF carved", dma_pool_free() == 0UL);

    /* 286 verified DRAM inside 1.5 MB model still carves XDMABUF */
    cksim_reset();
    ext_sim_set_kb(384UL);
    gxfer_test_force_cpu(GXFER_CPU_286);
    xms_driver_init(0u, 8u);
    r = call(XMS_FN_QUERY_FREE, 0, 0);
    check("DMA_NIC N4: 286 verified DRAM carves 128 KB XDMABUF (192 KB free)", r.ax == 192u && r.dx == 192u);
    check("DMA_NIC N4: 286 XDMABUF pool reserved (128 KB)", dma_pool_free() == 128UL * 1024UL);
#endif

    printf("\n--------------------------------------------\n");
    printf("XMS dispatcher host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
