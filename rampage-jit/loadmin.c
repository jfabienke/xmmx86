/*============================================================================
 * loadmin.c - minimal standalone 286 LOADALL bug repro / bisector for #7389.
 *
 * Bisects loadmin.asm's min_move(): T1 moves a word conventional->conventional
 * (exercises the LOADALL mechanism with NO extended access), T2 writes to
 * extended (es_base=1MB), T3 reads from extended (ds_base=1MB). Each step is
 * flushed to RESULT.TXT immediately so a hang or corruption is pinpointed.
 *
 * Build (DOS): nasm -f obj loadmin.asm -o loadmin.obj
 *              wcl -q -ms -0 -bcl=dos -fe=loadmin.exe loadmin.c loadmin.obj
 *============================================================================*/
#include <i86.h>
#include <stdio.h>

extern void min_move(unsigned long ds_base, unsigned long es_base);
#pragma aux min_move "_*" parm [ax dx] [bx cx] modify [ax bx cx dx si di es];

#define EXT_LIN 0x00100000UL

static unsigned int src[1] = { 0xA55A };
static unsigned int dst[1] = { 0x0000 };
static char line[80];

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

int main(void)
{
    unsigned long s = clin(src), d = clin(dst);

    say("loadmin - 286 LOADALL bisector (#7389)");
    sprintf(line, "src=%05lX dst=%05lX", s, d);  say(line);

    /* T1: conv -> conv. Exercises LOADALL mechanism with no extended memory. */
    dst[0] = 0; src[0] = 0xA55A;
    say("T1 pre  (conv -> conv)");
    min_move(s, d);
    sprintf(line, "T1 post (dst=%04X, expect A55A)", dst[0]);  say(line);

    /* T2: conv -> extended (write). */
    src[0] = 0x1234;
    say("T2 pre  (write conv -> extended)");
    min_move(s, EXT_LIN);
    say("T2 post (extended write returned)");

    /* T3: extended -> conv (read). */
    dst[0] = 0;
    say("T3 pre  (read extended -> conv)");
    min_move(EXT_LIN, d);
    sprintf(line, "T3 post (dst=%04X)", dst[0]);  say(line);

    say("ALLDONE");
    return 0;
}
