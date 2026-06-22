/*============================================================================
 * xmscheck.c - on-86Box validation of the XMMx86 engine + LOADALL execution
 *
 * The DOS analogue of boardmap/umafill for the XMS stack. Runs on a real (or
 * emulated) 286: detects the CPU, sizes extended memory, initialises the
 * managers, exercises A20 + HMA + EMB, and -- the point of the exercise --
 * performs a real 286 LOADALL round trip (conventional -> extended ->
 * conventional) and verifies the bytes survived.
 *
 * Each line is written to A:\RESULT.TXT with an append-open/close so DOS commits
 * it (directory + data) immediately -- if the bring-up LOADALL faults and resets
 * the 286, RESULT.TXT still shows exactly how far we got.
 *
 * Build (DOS): wmake xmscheck.exe
 *============================================================================*/

#include <stdio.h>
#include <string.h>
#include <dos.h>
#include "xms.h"
#include "xms_loadall.h"
#include "ext_mem.h"
#include "gxfer.h"

#define RESULT_FILE "RESULT.TXT"

static int g_pass = 0;
static int g_fail = 0;

/* Append one line to the result file (open/write/close => committed now) and
 * echo to the console. */
static void emit(const char *s)
{
    FILE *f;
    fputs(s, stdout);
    f = fopen(RESULT_FILE, "a");
    if (f) { fputs(s, f); fclose(f); }
}

static void ck(const char *what, int cond)
{
    char line[96];
    sprintf(line, cond ? "  PASS  %s\r\n" : "  FAIL  %s\r\n", what);
    emit(line);
    if (cond) g_pass++; else g_fail++;
}

static unsigned long lin_of(void __far *p)
{
    return ((unsigned long) FP_SEG(p) << 4) + (unsigned long) FP_OFF(p);
}

/* handle-0 (conventional) move offset = far pointer: (segment << 16) | offset */
static unsigned long farptr_enc(void __far *p)
{
    return ((unsigned long) FP_SEG(p) << 16) | (unsigned long) FP_OFF(p);
}

int main(void)
{
    static unsigned char src[64];
    static unsigned char dst[64];
    char          line[96];
    int           cpu, i, ok;
    unsigned long extkb, emb_lin = 0;
    unsigned char err = 0;
    unsigned int  h = 0;
    FILE         *f;

    /* truncate the result file, then append line by line */
    f = fopen(RESULT_FILE, "w");
    if (f) fclose(f);

    emit("XMMx86 on-hardware check\r\n");
    emit("------------------------\r\n");

    cpu = ck_cpu_type();
    sprintf(line, "CPU type      : %d (0=8086/88, 2=286, 3=386+)\r\n", cpu);
    emit(line);

    extkb = ext_mem_size_kb();
    sprintf(line, "Extended mem  : %lu KB above 1 MB\r\n", extkb);
    emit(line);

    xms_driver_init(0u, 32u);

    /* 8088/8086 degenerate path (#69): 20 address lines, no A20 gate -> nothing
     * above 1 MB is reachable, so the honest contract is UMB-only (no HMA, no
     * EMB). Assert those NEGATIVES as the expected result rather than running the
     * 286/386 EMB+mover exercise below, which would emit spurious FAILs here. */
    if (cpu < CPU_286) {
        unsigned long largest = 1UL, total = 1UL;
        emit("Mode          : 8088/8086 UMB-only (no HMA, no EMB)\r\n");
        ck("8086: no HMA advertised",       !xms_hma_exists());
        err = 0;
        ck("8086: HMA request refused",     !xms_hma_request(XMS_HMA_REQUEST_ALL, &err));
        xms_emb_query_free(&largest, &total);
        ck("8086: zero EMB free",           largest == 0UL && total == 0UL);
        err = 0;
        ck("8086: EMB alloc refused",       !xms_emb_alloc(4UL, &h, &err));
        sprintf(line, "RESULT: %d passed, %d failed\r\n", g_pass, g_fail);
        emit(line);
        return g_fail ? 1 : 0;
    }

    /* Drive the fast-mover self-test directly (the resident driver defers it to
     * the first XMS Move; here we exercise the primitive with A20 up, scratch at
     * the pool base which is free at this point). */
    if (extkb > 0UL) {
        unsigned char a20e = 0;
        xms_a20_local_enable(&a20e);
        g_xfer_self_test(ext_mem_base_kb() * 1024UL);
        xms_a20_local_disable(&a20e);
    }
    sprintf(line, "Fast mover    : %s\r\n",
            g_xfer_fast() ? "ENABLED (self-test passed)" : "off (Move disabled)");
    emit(line);
    if (cpu >= CPU_286 && extkb > 0UL)
        ck("fast-mover self-test enabled it", g_xfer_fast() == 1);

    ck("extended pool present", extkb > 0UL);
    ck("HMA reported to exist", xms_hma_exists());

    err = 0;
    ck("A20 local enable ok", xms_a20_local_enable(&err) && err == 0);
    ck("A20 physically enabled", xms_a20_query() == 1);

    err = 0;
    ck("HMA request ok", xms_hma_request(XMS_HMA_REQUEST_ALL, &err));
    err = 0;
    ck("HMA release ok", xms_hma_release(&err));

    err = 0;
    if (xms_emb_alloc(4UL, &h, &err)) {
        unsigned long lin = 0;
        ck("EMB alloc 4 KB ok", 1);
        if (xms_emb_lock(h, &lin, &err)) {
            emb_lin = lin;
            ck("EMB lock ok", 1);
            sprintf(line, "EMB linear    : %08lX\r\n", emb_lin);
            emit(line);
        } else {
            ck("EMB lock ok", 0);
        }
    } else {
        ck("EMB alloc 4 KB ok", 0);
    }

    /* EMB Move via the active CPU-native mover: conventional -> ext(h) -> conventional. */
    if (h != 0) {
        xms_move_t m;
        for (i = 0; i < 64; i++) src[i] = (unsigned char)(0x40 + i);
        memset(dst, 0, sizeof dst);
        err = 0;
        m.length = 64UL; m.src_handle = 0; m.src_offset = farptr_enc((void __far *) src);
        m.dst_handle = h; m.dst_offset = 0UL;
        xms_emb_move(&m, &err);
        m.length = 64UL; m.src_handle = h; m.src_offset = 0UL;
        m.dst_handle = 0; m.dst_offset = farptr_enc((void __far *) dst);
        xms_emb_move(&m, &err);
        ok = 1;
        for (i = 0; i < 64; i++) if (dst[i] != (unsigned char)(0x40 + i)) ok = 0;
        ck("EMB move (conv<->ext)", ok);
    }

    /* 286 LOADALL round trip -- gated behind A:\LOADALL.GO, since the bring-up
     * draft can fault/reset the 286. Default (no sentinel) skips it for a clean
     * run; create the file to attempt the fast path. */
    {
        FILE *g = fopen("LOADALL.GO", "r");
        if (g) {
            int a20;
            fclose(g);
            /* ensure A20 is enabled before the LOADALL round trip. */
            err = 0;
            xms_a20_local_enable(&err);
            a20 = xms_a20_query();
            sprintf(line, "LOADALL gate  : cpu=%d emb=%08lX a20=%d\r\n", cpu, emb_lin, a20);
            emit(line);
            if (cpu == CPU_286 && emb_lin != 0UL && a20 == 1) {
                for (i = 0; i < 64; i++) src[i] = (unsigned char)(0x80 + i);
                memset(dst, 0, sizeof dst);
                emit("LOADALL conv->ext ...\r\n");
                loadall_xfer(emb_lin, lin_of((void __far *) src), 64UL);
                emit("LOADALL ext->conv ...\r\n");
                loadall_xfer(lin_of((void __far *) dst), emb_lin, 64UL);
                ok = 1;
                for (i = 0; i < 64; i++) if (dst[i] != (unsigned char)(0x80 + i)) ok = 0;
                ck("LOADALL round trip conv<->ext", ok);
            }
        } else {
            emit("SKIP LOADALL (no LOADALL.GO; bring-up pending)\r\n");
        }
    }

    /* 386 unreal-mode round trip -- gated behind A:\UNREAL.GO. Routes through
     * the g_xfer dispatch with fast mode on, so 386+ selects the unreal mover. */
    {
        FILE *u = fopen("UNREAL.GO", "r");
        if (u) {
            int a20;
            fclose(u);
            err = 0;
            xms_a20_local_enable(&err);
            a20 = xms_a20_query();
            sprintf(line, "UNREAL gate   : cpu=%d emb=%08lX a20=%d\r\n", cpu, emb_lin, a20);
            emit(line);
            if (cpu == CPU_386 && emb_lin != 0UL && a20 == 1) {
                g_xfer_set_fast(1);             /* 386+ -> unreal-mode rep movsd */
                for (i = 0; i < 64; i++) src[i] = (unsigned char)(0xC0 + i);
                memset(dst, 0, sizeof dst);
                emit("UNREAL conv->ext ...\r\n");
                g_xfer_copy_lin(emb_lin, lin_of((void __far *) src), 64UL);
                emit("UNREAL ext->conv ...\r\n");
                g_xfer_copy_lin(lin_of((void __far *) dst), emb_lin, 64UL);
                g_xfer_set_fast(0);
                ok = 1;
                for (i = 0; i < 64; i++) if (dst[i] != (unsigned char)(0xC0 + i)) ok = 0;
                ck("UNREAL round trip conv<->ext", ok);
            }
        } else {
            emit("SKIP UNREAL (no UNREAL.GO; 386-only fast path)\r\n");
        }
    }

    sprintf(line, "RESULT: %d passed, %d failed\r\n", g_pass, g_fail);
    emit(line);
    return g_fail ? 1 : 0;
}
