/*============================================================================
 * wtr2.c - 286 LOADALL: does a WRITE re-poison an already-warmed read path?
 *
 * wrthenrd could not observe the write->read transition because its cold RD1
 * hangs first. This primes the high-DS read path FIRST (0-word warm-up), so the
 * reads get past the cold-start hang, then interleaves a write to see if the
 * write de-primes it:
 *
 *   seed -> warm-up(DS=1MB,0 words) -> RDa(512) -> WR(512) -> RDb(512) -> RDc
 *
 * Model A ("first cold read hangs; primed = always works"): RDb PASSES.
 * Model B ("a write de-primes the read path"): RDb HANGS (matches loadtest).
 *
 * Build: nasm -f obj loadall.asm ; wcl -ms -0 -zq -bcl=dos -fe=wtr2.exe \
 *        wtr2.c xms_loadall.c loadall.obj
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
static int rd_ok(unsigned char pat)
{
    int i; for (i = 0; i < 512; i++) if (rbuf[i] != (unsigned char)(i ^ pat)) return 0; return 1;
}

int main(void)
{
    unsigned long r = clin(rbuf), c = clin(cbuf);
    int i;

    say("wtr2 - warm, read, WRITE, read (does a write re-poison?) (#7389)");
    outp(0x92, (unsigned char)(inp(0x92) | 0x02));
    oracle_seed(0x5C);
    say("seeded 0x100000 ^5C via FFFF: window");

    /* WARM-UP: 0-word high-DS LOADALL, primes the read path (proven by warmup.c). */
    say("WARM pre (LOADALL DS=1MB, 0 words)");
    loadall_xfer(r, 0x100000UL, 1UL);
    say("WARM post");

    /* RDa: read now that the path is primed -> expect PASS. */
    memset(rbuf, 0xCC, sizeof rbuf);
    say("RDa pre  (read 512, primed)");
    loadall_xfer(r, 0x100000UL, 512UL);
    sprintf(linebuf, "RDa post (%s, rbuf0=%02X)", rd_ok(0x5C) ? "MATCH" : "BAD", rbuf[0]); say(linebuf);

    /* WR: write-direction LOADALL (ES.base=1MB, DS.base low). */
    for (i = 0; i < 512; i++) cbuf[i] = (unsigned char)(i ^ 0x77);
    say("WR  pre  (write conv->ext, ES.base=1MB)");
    loadall_xfer(0x100000UL, c, 512UL);
    say("WR  post");

    /* RDb: THE test - read right after the write. Hang here => write re-poisons. */
    memset(rbuf, 0xCC, sizeof rbuf);
    say("RDb pre  (read 512 immediately after the write)");
    loadall_xfer(r, 0x100000UL, 512UL);
    sprintf(linebuf, "RDb post (%s, rbuf0=%02X)", rd_ok(0x77) ? "MATCH" : "BAD", rbuf[0]); say(linebuf);

    /* RDc: one more read with no write between, to confirm steady state. */
    memset(rbuf, 0xCC, sizeof rbuf);
    say("RDc pre  (read 512 again, no write between)");
    loadall_xfer(r, 0x100000UL, 512UL);
    sprintf(linebuf, "RDc post (%s, rbuf0=%02X)", rd_ok(0x77) ? "MATCH" : "BAD", rbuf[0]); say(linebuf);

    say("ALLDONE - a write does NOT re-poison a primed read path");
    return 0;
}
