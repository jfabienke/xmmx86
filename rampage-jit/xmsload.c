/*============================================================================
 * xmsload.c - validate the LOADED XMM286.SYS through the INT 2Fh interface
 *
 * Run after DEVICE=XMM286.SYS: detect the XMM (INT 2Fh 4300h -> 80h), fetch the
 * entry point (4310h), and call XMS functions through it -- Get Version (00h),
 * Query Free (08h), Allocate (09h), Lock (0Ch) -- verifying the resident driver
 * + register trampoline end to end. Results are committed line-by-line to
 * A:\RESULT.TXT (the 86Box harness reads it back).
 *
 * Build (DOS): wcc -ms ... ; wlink system dos file xmsload.obj,xmscli.obj
 *============================================================================*/

#include <stdio.h>
#include <dos.h>                                 /* FP_SEG / FP_OFF */

struct xregs { unsigned ax, bx, cx, dx; };

extern unsigned char xms_detect(void);          /* watcall: INT 2Fh handshake */
extern void          xms_call(struct xregs *r); /* watcall: far-call entry */
extern unsigned int  xms_move(void *desc);      /* watcall: AH=0Bh, DS:desc */

/* byte-packed XMS move-descriptor field writers (offsets match the spec) */
static void put_dw(unsigned char *b, int off, unsigned long v)
{
    b[off] = (unsigned char) v;        b[off+1] = (unsigned char)(v >> 8);
    b[off+2] = (unsigned char)(v >> 16); b[off+3] = (unsigned char)(v >> 24);
}
static void put_w(unsigned char *b, int off, unsigned int v)
{
    b[off] = (unsigned char) v; b[off+1] = (unsigned char)(v >> 8);
}
static unsigned long farptr(void *p)             /* near ptr -> seg:off dword */
{
    void __far *fp = (void __far *) p;
    return ((unsigned long) FP_SEG(fp) << 16) | FP_OFF(fp);
}

static int g_pass = 0;
static int g_fail = 0;

static void emit(const char *s)
{
    FILE *f;
    fputs(s, stdout);
    f = fopen("RESULT.TXT", "a");
    if (f) { fputs(s, f); fclose(f); }
}

static void ck(const char *what, int cond)
{
    char b[80];
    sprintf(b, cond ? "  PASS  %s\r\n" : "  FAIL  %s\r\n", what);
    emit(b);
    if (cond) g_pass++; else g_fail++;
}

int main(void)
{
    struct xregs r;
    char  b[80];
    unsigned char al;
    FILE *f;

    f = fopen("RESULT.TXT", "w");
    if (f) fclose(f);

    emit("XMM286.SYS client check (via INT 2Fh)\r\n");
    emit("-------------------------------------\r\n");

    al = xms_detect();
    sprintf(b, "INT 2Fh 4300h -> AL=%02X\r\n", (unsigned) al);
    emit(b);
    ck("XMM installed (AL=80h)", al == 0x80);

    if (al == 0x80) {
        r.ax = 0x0000; r.bx = 0; r.cx = 0; r.dx = 0;   /* AH=00: Get Version */
        xms_call(&r);
        sprintf(b, "Get Version  -> AX=%04X DX=%04X\r\n", r.ax, r.dx);
        emit(b);
        ck("version == 0x0300", r.ax == 0x0300);
        ck("HMA-exists flag (DX bit0)", (r.dx & 1) == 1);

        r.ax = 0x0800;                                  /* AH=08: Query Free */
        xms_call(&r);
        sprintf(b, "Query Free   -> largest=%u KB total=%u KB\r\n", r.ax, r.dx);
        emit(b);
        ck("free memory reported", r.ax > 0);

        r.ax = 0x0900; r.dx = 4;                        /* AH=09: Allocate 4 KB */
        xms_call(&r);
        ck("Allocate 4 KB (AX=1)", r.ax == 1);

        if (r.ax == 1) {
            unsigned handle = r.dx;
            r.ax = 0x0C00; r.dx = handle;               /* AH=0C: Lock */
            xms_call(&r);
            sprintf(b, "Lock handle  -> DX:BX=%04X:%04X\r\n", r.dx, r.bx);
            emit(b);
            ck("Lock (AX=1)", r.ax == 1);
            /* The locked block must live in extended memory (linear >= 1 MB).
             * Not exactly 0x100000: a boot-time XMS client may already hold the
             * pool base, so the handle legitimately lands higher. */
            ck("locked linear in ext memory (>= 1 MB)", r.dx >= 0x0010);

            /* XMS Move (0Bh) round trip: conv(src) -> ext(handle) -> conv(dst).
             * The first Move drives the driver's deferred fast-mover self-test
             * (#64); a correct round trip proves the resident fast path. */
            {
                static unsigned char src[32], dst[32];
                unsigned char mv[16];
                int j, ok2 = 1;
                for (j = 0; j < 32; j++) { src[j] = (unsigned char)(0x20 + j); dst[j] = 0; }
                put_dw(mv, 0, 32UL); put_w(mv, 4, 0); put_dw(mv, 6, farptr(src));
                put_w(mv, 10, handle); put_dw(mv, 12, 0UL);
                xms_move(mv);                                   /* conv -> ext  */
                put_dw(mv, 0, 32UL); put_w(mv, 4, handle); put_dw(mv, 6, 0UL);
                put_w(mv, 10, 0); put_dw(mv, 12, farptr(dst));
                xms_move(mv);                                   /* ext  -> conv */
                for (j = 0; j < 32; j++) if (dst[j] != (unsigned char)(0x20 + j)) ok2 = 0;
                ck("Move round trip conv<->ext (resident fast path)", ok2);
            }
        }
    }

    sprintf(b, "RESULT: %d passed, %d failed\r\n", g_pass, g_fail);
    emit(b);
    return g_fail ? 1 : 0;
}
