/*============================================================================
 * prtest.c - drive the STANDALONE probes (prasm.asm), which share no code with
 * the resident loadall.asm mover. Controlled A/B experiment, identical LOADALL
 * DS.base=0x100000 setup, differing ONLY in the access:
 *   A) probe_read()     - one plain `mov bl,[0]`
 *   B) probe_read_rep() - `rep movsw` string read
 * A freeze in B but not A isolates the trigger to the REP string read through a
 * cached base >=1MB, in code independent of our mover.
 *
 * Build: nasm -f obj prasm.asm -o prasm.obj ; wcl -ms -0 -zq -bcl=dos \
 *        -fe=prtest.exe prtest.c prasm.obj
 *============================================================================*/
#include <i86.h>
#include <conio.h>
#include <stdio.h>

extern unsigned probe_read(void);          /* single mov  */
extern unsigned probe_read_rep(void);      /* rep movsw   */
#pragma aux probe_read     "_*" value [ax] modify [ax bx cx dx si di es];
#pragma aux probe_read_rep "_*" value [ax] modify [ax bx cx dx si di es];

static void say(const char *s)
{
    FILE *f = fopen("RESULT.TXT", "a");
    if (f) { fputs(s, f); fputs("\r\n", f); fclose(f); }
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

/* report the bulletproof scratch signal (phys 0x4F0 byte, 0x4F1 sentinel) */
static void report_scratch(void)
{
    volatile unsigned char __far *val = (unsigned char __far *) MK_FP(0x0000, 0x04F0);
    volatile unsigned char __far *snt = (unsigned char __far *) MK_FP(0x0000, 0x04F1);
    unsigned char v = *val, sn = *snt;
    if (sn != 0xE7)       say("  SCRATCH: sentinel NOT set - access never completed (FROZE)");
    else if (v == 0x5C)   say("  SCRATCH: byte = 5C  => READ COMPLETED, correct value");
    else                  say("  SCRATCH: byte = other => read completed, WRONG value");
}

static void clear_scratch(void)
{
    volatile unsigned char __far *snt = (unsigned char __far *) MK_FP(0x0000, 0x04F1);
    *snt = 0x00;
}

int main(void)
{
    volatile unsigned char __far *o = (unsigned char __far *) MK_FP(0xFFFF, 0x0010);

    say("=== BOOT ===");
    say("prtest - STANDALONE LOADALL, A/B: single mov vs rep movsw ext-DS read");
    if (!a20_verify()) { say("A20 will not hold - abort"); return 1; }
    say("A20 ok");
    *o = 0x5C;
    say("seeded phys 0x100000 = 0x5C via FFFF: window");

    /* --- A: single mov --- */
    clear_scratch();
    say("A pre  (probe_read: single `mov bl,[0]`, DS.base=1MB)");
    (void) probe_read();
    say("A post (returned - did not freeze)");
    report_scratch();

    /* --- B: rep movsw (the mover's instruction) --- */
    clear_scratch();
    say("B pre  (probe_read_rep: `rep movsw` reading DS.base=1MB)");
    (void) probe_read_rep();
    say("B post (returned - did not freeze)");
    report_scratch();

    say("(done)");
    return 0;
}
