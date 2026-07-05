/*============================================================================
 * ldrd.c - clean re-verification: does a 286 LOADALL READ (DS.base>=1MB) hang?
 *
 * Supersedes loadtest.c's read finding. #7389 was closed: the 286 interpreter
 * (loadall_load_segment) sets DS.base and ES.base identically, so per source a
 * read should work. loadtest.c's R1 was the 3rd LOADALL call (after W1,W2), so a
 * hang there could be a multi-call artifact, not a read-direction one.
 *
 * This probe removes every confound:
 *   1. Seed phys 0x100000..0x1001FF via the TRUSTED FFFF: window (NO LOADALL).
 *   2. The FIRST and ONLY LOADALL call is a READ 0x100000->conv.
 *   3. Then (machine still alive?) do one WRITE as a liveness control.
 * Each step is persisted line-by-line to RESULT.TXT so a hang is pinpointed.
 *
 * Build: nasm -f obj loadall.asm ; wcl -ms -0 -zq -bcl=dos -fe=ldrd.exe \
 *        ldrd.c xms_loadall.c loadall.obj
 *============================================================================*/

#include <i86.h>
#include <conio.h>
#include <stdio.h>
#include <string.h>

extern int loadall_xfer(unsigned long dst_lin, unsigned long src_lin, unsigned long len);

static unsigned char rbuf[512], cbuf[512];
static char linebuf[128];

static void say(const char *s)
{
    FILE *f = fopen("RESULT.TXT", "a");
    if (f) { fputs(s, f); fputs("\r\n", f); fclose(f); }
}

static unsigned long clin(void *p)
{
    unsigned char __far *f = (unsigned char __far *) p;
    return ((unsigned long) FP_SEG(f) << 4) + FP_OFF(f);
}

static int a20_verify(void)
{
    volatile unsigned char __far *hi = (unsigned char __far *) MK_FP(0xFFFF, 0x0510);
    volatile unsigned char __far *lo = (unsigned char __far *) MK_FP(0x0000, 0x0510);
    unsigned char save;
    outp(0x92, (unsigned char)(inp(0x92) | 0x02));
    save = *lo; *lo = 0x11; *hi = 0xEE;
    if (*lo == 0xEE) { *lo = save; return 0; }
    *lo = save; return 1;
}

/* Seed / read phys 0x100000 via the FFFF:0010 real-mode HMA window (trusted). */
static void oracle_seed(unsigned char pat)
{
    volatile unsigned char __far *o = (unsigned char __far *) MK_FP(0xFFFF, 0x0010);
    int i; for (i = 0; i < 512; i++) o[i] = (unsigned char)(i ^ pat);
}
static int oracle_is(unsigned char pat)
{
    volatile unsigned char __far *o = (unsigned char __far *) MK_FP(0xFFFF, 0x0010);
    int i; for (i = 0; i < 512; i++) if (o[i] != (unsigned char)(i ^ pat)) return 0; return 1;
}

int main(void)
{
    int i, ok;
    /* NO truncate: append across (re)boots so a fault->reset LOOP is visible as
     * repeated "=== BOOT ===" markers; a single true freeze shows exactly one. */
    say("=== BOOT ===");

    say("ldrd - 286 LOADALL READ, isolated first-and-only call");
    if (!a20_verify()) { say("A20 will not hold - abort"); return 1; }
    say("A20 ok");

    /* 1. seed 0x100000 via the trusted FFFF: window (no LOADALL yet) */
    oracle_seed(0x5C);
    sprintf(linebuf, "seed 0x100000 ^5C via FFFF: window: %s", oracle_is(0x5C) ? "YES" : "no");
    say(linebuf);

    /* 1b. ISOLATE: execute LOADALL with DS.base=0x100000 but len=1 -> words=0, so
     *    rep movsw is a no-op (NO ext read). If this completes but the real read
     *    below freezes, the fault is the movsw MEMORY READ, not LOADALL itself. */
    say("L0 pre (LOADALL high-DS, ZERO-length, no read)");
    loadall_xfer(clin(rbuf), 0x100000UL, 1UL);
    say("L0 post - LOADALL with high DS base is FINE");

    /* 2. THE READ - the actual ext-DS memory read via rep movsw. */
    memset(rbuf, 0xCC, sizeof rbuf);
    say("READ pre (ext->conv, rep movsw reads DS.base>=1MB)");
    loadall_xfer(clin(rbuf), 0x100000UL, 512UL);
    say("READ post - DID NOT HANG");
    ok = 1; for (i = 0; i < 512; i++) if (rbuf[i] != (unsigned char)(i ^ 0x5C)) { ok = 0; break; }
    sprintf(linebuf, "READ matches ^5C: %s [rbuf0=%02X rbuf1=%02X]", ok ? "YES" : "no", rbuf[0], rbuf[1]);
    say(linebuf);

    /* 3. liveness control: a WRITE after the read (known-good direction) */
    for (i = 0; i < 512; i++) cbuf[i] = (unsigned char)(i ^ 0x77);
    say("WRITE pre (liveness, conv->ext)");
    loadall_xfer(0x100000UL, clin(cbuf), 512UL);
    say("WRITE post");
    sprintf(linebuf, "WRITE oracle ^77: %s", oracle_is(0x77) ? "YES" : "no"); say(linebuf);

    say("(done)");
    return 0;
}
