/*============================================================================
 * movtest.c - does the g_xfer mover READ extended memory correctly on QEMU?
 *
 * Companion to loadtest.c. loadtest showed 86Box's 286 LOADALL *read* path
 * (ext->conv, DS.base>=1MB) HANGS while writes work. QEMU has no 286 (486 floor),
 * so it can't run the 286 LOADALL path at all -- but the driver uses the 386+
 * UNREAL mover on QEMU, so the meaningful cross-check is: does that mover's READ
 * direction work? If yes on QEMU, the hang is 86Box-286-core-specific.
 *
 * Drives g_xfer_copy_lin() (auto-selects unreal on 386+) both directions against
 * an independent oracle:
 *   - WRITE conv->0x100000, verified via the trusted FFFF: window (A20 on).
 *   - READ  0x100000->conv, compared to a FFFF:-written sentinel  <-- the analogue
 *     of loadtest's hanging R1.
 *   - round-trip at 0x400000 (4 MB) too: flat QEMU RAM, write then read back.
 *
 * Output: ASCII to port 0xE9 (QEMU -debugcon), real-time + survives a kill.
 * Build: nasm -f obj loadall.asm ; nasm -f obj ckcpu.asm ; nasm -f obj unreal.asm
 *   wcl -ms -0 -zq -bcl=dos -fe=movtest.exe movtest.c gxfer.c xms_loadall.c \
 *       loadall.obj ckcpu.obj unreal.obj
 *============================================================================*/

#include <i86.h>
#include <conio.h>
#include <dos.h>
#include <string.h>
#include "gxfer.h"

static unsigned char cbuf[512], rbuf[512];

static void e9(const char *s) { while (*s) outp(0xE9, (unsigned char)*s++); }
static void e9hex(unsigned char b)
{ const char *h = "0123456789ABCDEF"; outp(0xE9, h[b >> 4]); outp(0xE9, h[b & 15]); }

static unsigned long clin(void *p)
{
    unsigned char __far *f = (unsigned char __far *) p;
    return ((unsigned long) FP_SEG(f) << 4) + FP_OFF(f);
}

static int fill_check(volatile unsigned char __far *o, unsigned char pat)
{ int i; for (i = 0; i < 512; i++) if (o[i] != (unsigned char)(i ^ pat)) return 0; return 1; }

int main(void)
{
    volatile unsigned char __far *hma = (unsigned char __far *) MK_FP(0xFFFF, 0x0010); /* 0x100000 */
    gxfer_caps_t caps;
    union REGS r;
    int i, ok;

    e9("movtest: g_xfer extended READ on QEMU\r\n");
    g_xfer_init(&caps);
    e9("mover="); e9(caps.name ? caps.name : "?");
    e9(" over1MB="); outp(0xE9, (caps.flags & GXFER_F_OVER1MB) ? '1' : '0'); e9("\r\n");

    outp(0x92, (unsigned char)(inp(0x92) | 0x02));        /* fast A20 */
    r.x.ax = 0x2401; int86(0x15, &r, &r);                 /* + BIOS A20 */
    e9("A20 enabled\r\n");

    /* THE key test: the driver's own fast-path self-test does a conv->ext->conv
     * round-trip (incl. the ext READ-back) and enables g_fast iff it verifies.
     * This is the exact analogue of loadtest's hung 286 R1, on the 386 mover. */
    ok = g_xfer_self_test(0x400000UL);
    e9("g_xfer_self_test(0x400000): "); e9(ok ? "PASS" : "FAIL");
    e9(" g_fast="); outp(0xE9, g_xfer_fast() ? '1' : '0'); e9("\r\n");

    /* WRITE: conv -> 0x100000, verify via FFFF: oracle */
    for (i = 0; i < 512; i++) cbuf[i] = (unsigned char)(i ^ 0xA5);
    g_xfer_copy_lin(0x100000UL, clin(cbuf), 512UL);
    e9("W 0x100000 oracle ^A5: "); e9(fill_check(hma, 0xA5) ? "YES\r\n" : "no\r\n");

    /* READ: sentinel 0x100000 via FFFF:, then g_xfer READ it back to conv */
    for (i = 0; i < 512; i++) hma[i] = (unsigned char)(i ^ 0x3C);
    memset(rbuf, 0, sizeof rbuf);
    e9("R pre (g_xfer read 0x100000->conv)\r\n");
    g_xfer_copy_lin(clin(rbuf), 0x100000UL, 512UL);
    e9("R post\r\n");
    ok = 1; for (i = 0; i < 512; i++) if (rbuf[i] != (unsigned char)(i ^ 0x3C)) { ok = 0; break; }
    e9("R read matches ^3C: "); e9(ok ? "YES" : "no"); e9(" [rbuf0="); e9hex(rbuf[0]); e9("]\r\n");

    /* round-trip at 0x400000 (4 MB, flat QEMU RAM) */
    for (i = 0; i < 512; i++) cbuf[i] = (unsigned char)(i ^ 0x77);
    g_xfer_copy_lin(0x400000UL, clin(cbuf), 512UL);
    memset(rbuf, 0, sizeof rbuf);
    g_xfer_copy_lin(clin(rbuf), 0x400000UL, 512UL);
    ok = 1; for (i = 0; i < 512; i++) if (rbuf[i] != (unsigned char)(i ^ 0x77)) { ok = 0; break; }
    e9("RT 0x400000 write+read: "); e9(ok ? "OK\r\n" : "FAIL\r\n");

    e9("(done)\r\n");
    return 0;
}
