/*============================================================================
 * warmup.c - 286 LOADALL: does a prior "warm-up" LOADALL enable a high read?
 *
 * sizesweep (seed -> L0 words=0 -> R2..R512) passes; wrthenrd (seed -> RD 512
 * as the first substantive LOADALL) hangs -- yet the 512-read call is identical.
 * The only difference is the preceding LOADALL(s). This tests the minimal claim:
 * a single words=0 "warm-up" LOADALL (DS.base>=1MB, rep movsw a no-op) before
 * the real read. If W1 (the warm-up) + RD (512) both post, the warm-up enables
 * it; if RD still hangs, the smaller reads in sizesweep matter (or it's timing).
 *
 * Build: nasm -f obj loadall.asm ; wcl -ms -0 -zq -bcl=dos -fe=warmup.exe \
 *        warmup.c xms_loadall.c loadall.obj
 *============================================================================*/
#include <i86.h>
#include <conio.h>
#include <stdio.h>
#include <string.h>

extern int loadall_xfer(unsigned long dst_lin, unsigned long src_lin, unsigned long len);

static unsigned char rbuf[512];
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
    unsigned long r = clin(rbuf);
    int i, ok;

    say("warmup - 286 LOADALL warm-up-then-512-read (#7389)");
    outp(0x92, (unsigned char)(inp(0x92) | 0x02));
    oracle_seed(0x5C);
    say("seeded 0x100000 ^5C via FFFF: window");

    /* W1: warm-up LOADALL, DS.base=0x100000, ZERO words (no actual read). */
    say("W1 pre  (warm-up LOADALL high-DS, 0 words)");
    loadall_xfer(r, 0x100000UL, 1UL);
    say("W1 post (warm-up returned)");

    /* RD: the real 512-byte read, DIRECTLY after the warm-up (no small reads). */
    memset(rbuf, 0xCC, sizeof rbuf);
    say("RD pre  (read 512 ext->conv, right after warm-up)");
    loadall_xfer(r, 0x100000UL, 512UL);
    ok = 1; for (i = 0; i < 512; i++) if (rbuf[i] != (unsigned char)(i ^ 0x5C)) { ok = 0; break; }
    sprintf(linebuf, "RD post (data %s, rbuf0=%02X)", ok ? "MATCH" : "BAD", rbuf[0]); say(linebuf);
    say("ALLDONE - warm-up enabled the read");
    return 0;
}
