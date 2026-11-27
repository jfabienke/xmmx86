/*============================================================================
 * sizesweep.c - 286 LOADALL extended-DS READ: is the hang size-dependent?
 *
 * Uses the PROVEN production mover (loadall_xfer / loadall.asm -- the same code
 * whose WRITES verify byte-exact, so its LOADALL-table build is correct) to
 * isolate the read hang for 86Box issue #7389 on a fixed (>= 9324e7a) build.
 *
 *   L0: loadall_xfer(len=1) -> words=0 -> LOADALL loads DS.base=0x100000 but
 *       rep movsw is a NO-OP (no memory read). Expected: completes.
 *   Rn: loadall_xfer(len=2,4,...,512) -> read n words through DS.base>=1MB.
 *       First step with no "post" line = the read size that hangs.
 *
 * If L0 completes and even the 1-word read (len=2) hangs, the fault is the
 * rep-movsw MEMORY READ through a >=1MB segment base -- NOT LOADALL segment
 * loading (which 9324e7a fixed). Seed via the trusted FFFF:0010 HMA window.
 *
 * Build: nasm -f obj loadall.asm ; wcl -ms -0 -zq -bcl=dos -fe=sizesweep.exe \
 *        sizesweep.c xms_loadall.c loadall.obj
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
    static unsigned int sizes[] = { 2, 4, 8, 16, 64, 256, 512 };
    unsigned long r = clin(rbuf);
    int i;

    say("sizesweep - 286 LOADALL ext-DS read, size sweep (#7389)");
    outp(0x92, (unsigned char)(inp(0x92) | 0x02));      /* A20 on */
    oracle_seed(0x5C);                                  /* seed 0x100000 via FFFF: window */
    say("seeded 0x100000 via FFFF: window (no LOADALL)");

    /* L0: LOADALL with DS.base=0x100000 but ZERO words -> no actual read */
    say("L0 pre  (LOADALL high-DS, 0 words, no read)");
    loadall_xfer(r, 0x100000UL, 1UL);
    say("L0 post (LOADALL high-DS returned - segment load is FINE)");

    /* Sweep actual reads by size; first missing "post" = the hang size */
    for (i = 0; i < (int)(sizeof sizes / sizeof sizes[0]); i++) {
        unsigned int n = sizes[i];
        memset(rbuf, 0xCC, sizeof rbuf);
        sprintf(linebuf, "R%u pre  (read %u bytes / %u words, ds.base>=1MB)",
                n, n, n / 2);
        say(linebuf);
        loadall_xfer(r, 0x100000UL, (unsigned long) n);
        sprintf(linebuf, "R%u post (OK, rbuf[0]=%02X expect 5C)", n, rbuf[0]);
        say(linebuf);
    }
    say("ALLDONE - no read size hung");
    return 0;
}
