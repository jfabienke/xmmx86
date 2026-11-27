/*============================================================================
 * wrthenrd.c - 286 LOADALL: does a WRITE-LOADALL poison a following READ-LOADALL?
 *
 * sizesweep.c proved an ISOLATED ext-DS read (seeded via the FFFF: window, no
 * prior LOADALL) works at every size on both old and fixed 86Box. loadtest.c
 * (W1,W2 write-LOADALLs then an R1 read-LOADALL) hangs on both. This isolates
 * the transition: seed -> READ (no prior LOADALL) -> WRITE -> READ. If read#1
 * works and read#2 (after the write) hangs, the fault is CPU state a write-
 * direction LOADALL (ES.base>=1MB) leaves behind that breaks the next read-
 * direction LOADALL (DS.base>=1MB) -- a multi-call carryover, not read-direction.
 *
 * Step 4 re-seeds + toggles A20 between the write and read#2 to test whether
 * anything short of that clears the poisoned state.
 *
 * Build: nasm -f obj loadall.asm ; wcl -ms -0 -zq -bcl=dos -fe=wrthenrd.exe \
 *        wrthenrd.c xms_loadall.c loadall.obj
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
static void oracle_seed(unsigned char pat)
{
    volatile unsigned char __far *o = (unsigned char __far *) MK_FP(0xFFFF, 0x0010);
    int i; for (i = 0; i < 512; i++) o[i] = (unsigned char)(i ^ pat);
}

int main(void)
{
    unsigned long r = clin(rbuf), c = clin(cbuf);
    int i, ok;

    say("wrthenrd - 286 LOADALL write-then-read poisoning (#7389)");
    outp(0x92, (unsigned char)(inp(0x92) | 0x02));      /* A20 on */
    oracle_seed(0x5C);
    say("seeded 0x100000 ^5C via FFFF: window");

    /* READ #1: isolated read, no prior LOADALL (sizesweep says this works). */
    memset(rbuf, 0xCC, sizeof rbuf);
    say("RD1 pre  (read ext->conv, NO prior LOADALL)");
    loadall_xfer(r, 0x100000UL, 512UL);
    ok = 1; for (i = 0; i < 512; i++) if (rbuf[i] != (unsigned char)(i ^ 0x5C)) { ok = 0; break; }
    sprintf(linebuf, "RD1 post (data %s, rbuf0=%02X)", ok ? "MATCH" : "BAD", rbuf[0]); say(linebuf);

    /* WRITE: conv->ext, ES.base>=1MB (loadtest says this works). */
    for (i = 0; i < 512; i++) cbuf[i] = (unsigned char)(i ^ 0x77);
    say("WR  pre  (write conv->ext, ES.base>=1MB)");
    loadall_xfer(0x100000UL, c, 512UL);
    say("WR  post (write returned)");

    /* READ #2: read-LOADALL immediately after a write-LOADALL. THE test. */
    memset(rbuf, 0xCC, sizeof rbuf);
    say("RD2 pre  (read ext->conv, RIGHT AFTER a write-LOADALL)");
    loadall_xfer(r, 0x100000UL, 512UL);
    ok = 1; for (i = 0; i < 512; i++) if (rbuf[i] != (unsigned char)(i ^ 0x77)) { ok = 0; break; }
    sprintf(linebuf, "RD2 post (data %s, rbuf0=%02X)", ok ? "MATCH" : "BAD", rbuf[0]); say(linebuf);

    /* If RD2 hung we never get here. If it survived, prove a 2nd write+read too. */
    say("RD3 pre  (write then read again, confirm stable)");
    for (i = 0; i < 512; i++) cbuf[i] = (unsigned char)(i ^ 0x33);
    loadall_xfer(0x100000UL, c, 512UL);
    memset(rbuf, 0xCC, sizeof rbuf);
    loadall_xfer(r, 0x100000UL, 512UL);
    ok = 1; for (i = 0; i < 512; i++) if (rbuf[i] != (unsigned char)(i ^ 0x33)) { ok = 0; break; }
    sprintf(linebuf, "RD3 post (data %s, rbuf0=%02X)", ok ? "MATCH" : "BAD", rbuf[0]); say(linebuf);

    say("ALLDONE - write-then-read did NOT hang");
    return 0;
}
