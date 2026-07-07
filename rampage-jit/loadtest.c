/*============================================================================
 * loadtest.c - does 86Box execute 286 LOADALL (0F 05) as a real memory mover?
 *
 * flopdma.c's read-backs at 0x200000 failed via BOTH 286 LOADALL and INT 15h
 * AH=87h, which I'd mis-read as "LOADALL is broken on 86Box." This probe settles
 * it by driving loadall_xfer() (the resident's 286 mover) directly at 0x100000
 * (proven real RAM by flopdma's FFFF: window) and checking each move against that
 * trusted oracle, isolating a 2nd-LOADALL-call effect from a read-direction one.
 *
 * FINDINGS (deskmaster286 @4MB AND plain-AT ibmat, both 86Box):
 *   - 86Box DOES implement 286 LOADALL (opLOADALL, x86_ops_misc.h:891).
 *   - WRITE (conv->extended, ES.base>=1MB): works, repeatedly, oracle-confirmed.
 *   - READ  (extended->conv, DS.base>=1MB): HANGS the machine.
 *   The split is machine-independent -> a 86Box 286-core limitation in the
 *   extended-DS read path (opLOADALL tracks NOTFLATDS/NOTFLATSS but has no
 *   NOTFLATES, so ext-DS reads and ext-ES writes take different paths). Real 286
 *   hardware supports ext-DS reads (the LOADALL unreal-mode technique), so this
 *   is an emulator wall, not a defect in loadall.asm.
 *
 * Build: nasm -f obj loadall.asm ; wcl -ms -0 -zq -bcl=dos -fe=loadtest.exe \
 *        loadtest.c xms_loadall.c loadall.obj
 * Boot floppy must be mounted on drive A: (fdd_01_fn); output is persisted line-
 * by-line to RESULT.TXT so it survives the hang (86Box flushes the image live).
 *============================================================================*/

#include <i86.h>
#include <conio.h>
#include <stdio.h>
#include <string.h>

extern int loadall_xfer(unsigned long dst_lin, unsigned long src_lin, unsigned long len);

static unsigned char cbuf[512], rbuf[512];

/* Persist each line to the floppy IMMEDIATELY (open/append/close) so output
 * survives if a later step hangs the machine -- the whole point of this probe. */
static void say(const char *s)
{
    FILE *f = fopen("RESULT.TXT", "a");
    if (f) { fputs(s, f); fputs("\r\n", f); fclose(f); }
}
static char linebuf[128];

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

/* oracle read of the HMA via the trusted FFFF: window */
static int oracle_is(unsigned char pat)
{
    volatile unsigned char __far *o = (unsigned char __far *) MK_FP(0xFFFF, 0x0010);
    int i; for (i = 0; i < 512; i++) if (o[i] != (unsigned char)(i ^ pat)) return 0; return 1;
}

int main(void)
{
    int i;
    FILE *f = fopen("RESULT.TXT", "w"); if (f) fclose(f);           /* truncate */

    say("loadtest - 286 LOADALL: isolate 2nd-call vs read-direction");
    if (!a20_verify()) { say("A20 will not hold - abort"); return 1; }
    say("A20 ok");

    /* W1: 1st LOADALL, WRITE conv->0x100000, pattern ^0xA5 */
    for (i = 0; i < 512; i++) cbuf[i] = (unsigned char)(i ^ 0xA5);
    say("W1 pre (write #1)"); loadall_xfer(0x100000UL, clin(cbuf), 512UL); say("W1 post");
    sprintf(linebuf, "W1 oracle ^A5: %s", oracle_is(0xA5) ? "YES" : "no"); say(linebuf);

    /* W2: 2nd LOADALL, SAME write direction, pattern ^0x33 -> isolates "2nd call" */
    for (i = 0; i < 512; i++) cbuf[i] = (unsigned char)(i ^ 0x33);
    say("W2 pre (write #2, same dir)"); loadall_xfer(0x100000UL, clin(cbuf), 512UL); say("W2 post");
    sprintf(linebuf, "W2 oracle ^33: %s", oracle_is(0x33) ? "YES" : "no"); say(linebuf);

    /* R1: LOADALL READ 0x100000->conv -> isolates "read direction" */
    memset(rbuf, 0, sizeof rbuf);
    say("R1 pre (read)"); loadall_xfer(clin(rbuf), 0x100000UL, 512UL); say("R1 post");
    { int ok = 1; for (i = 0; i < 512; i++) if (rbuf[i] != (unsigned char)(i ^ 0x33)) { ok = 0; break; }
      sprintf(linebuf, "R1 read matches ^33: %s [rbuf0=%02X]", ok ? "YES" : "no", rbuf[0]); say(linebuf); }

    say("(done)");
    return 0;
}
