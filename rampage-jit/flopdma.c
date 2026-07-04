/*============================================================================
 * flopdma.c - device-side DMA-into-extended-memory e2e proof (86Box-validatable)
 *
 * Proves what a software-requested 8237 transfer could not (86Box models DMA
 * device-driven): a REAL device (the floppy, 8237 ch2, 24-bit via the page
 * register) can DMA into memory AT/above the 1 MB line, and the CPU reads it
 * back. Target = the HMA (0x100000), read back through a real-mode FFFF:xxxx far
 * pointer with A20 enabled -- no LOADALL, no INT 15h AH=87h, no driver, so the
 * only thing under test is: does 86Box's floppy DMA honor the page register and
 * land the sector at a physical address >= 1 MB.
 *
 *   1. Enable + VERIFY A20 (SCAT fast-A20 via port 0x92). Abort if it won't hold,
 *      so a DMA to 0x100000 can never wrap into the low 64 KB.
 *   2. INT 13h golden read of cyl0/head0/sec1 (also spins the motor / seeks cyl0).
 *   3. Sentinel-fill the HMA, then manually program 8237 ch2 (page=0x10) + the
 *      765 FDC to read the SAME sector into physical 0x100000. IRQ6 masked.
 *   4. Read the HMA via FFFF:0010 and memcmp vs golden (+ the 0x55AA signature).
 *
 * Run with NO XMS/HMA manager loaded (the HMA must be free). Build:
 *   wcl -ms -0 -zq -bcl=dos -fe=flopdma.exe flopdma.c
 *============================================================================*/

#include <i86.h>
#include <conio.h>
#include <dos.h>
#include <stdio.h>
#include <string.h>

static unsigned char golden[512];

#define HMA_SEG   0xFFFFu           /* FFFF:0010 == physical 0x100000 (needs A20) */
#define HMA_OFF   0x0010u

/*--- INT 13h golden read: cyl0 head0 sec1 drive0 --------------------------*/
static int bios_read(unsigned char *buf)
{
    union REGS r; struct SREGS s;
    segread(&s);
    r.h.ah = 0x02; r.h.al = 1; r.h.ch = 0; r.h.cl = 1; r.h.dh = 0; r.h.dl = 0;
    s.es = FP_SEG((void __far *) buf); r.x.bx = FP_OFF((void __far *) buf);
    int86x(0x13, &r, &r, &s);
    return (r.x.cflag) ? -1 : 0;
}

/*--- A20: enable via port 0x92 and verify it does not wrap ------------------*/
static int a20_enable_verify(void)
{
    volatile unsigned char __far *hi = (unsigned char __far *) MK_FP(HMA_SEG, 0x0510);   /* 0x100500 */
    volatile unsigned char __far *lo = (unsigned char __far *) MK_FP(0x0000, 0x0510);    /* 0x000500 */
    unsigned char save;
    outp(0x92, (unsigned char)(inp(0x92) | 0x02));   /* SCAT fast A20 enable */
    save = *lo;
    *lo = 0x11; *hi = 0xEE;                           /* if A20 off, *hi aliases *lo */
    if (*lo == 0xEE) { *lo = save; return 0; }        /* wrapped -> A20 not held */
    *lo = save;
    return 1;
}

/*--- 765 FDC main-status polling ------------------------------------------*/
static int wait_cmd(void)
{ long i; for (i = 0; i < 400000L; i++) if ((inp(0x3F4) & 0xC0) == 0x80) return 1; return 0; }
static int wait_res(void)
{ long i; for (i = 0; i < 4000000L; i++) if ((inp(0x3F4) & 0xC0) == 0xC0) return 1; return 0; }

/*--- manual 8237 ch2 + FDC read of cyl0/head0/sec1 into physical T --------*/
static int fdc_dma_read(unsigned long T, unsigned char res[7])
{
    unsigned int  addr = (unsigned int)(T & 0xFFFFUL);
    unsigned char page = (unsigned char)((T >> 16) & 0xFFUL);
    unsigned int  cnt  = 512 - 1;
    unsigned char imr;
    int i, rc = 0;

    imr = (unsigned char) inp(0x21);
    outp(0x21, (unsigned char)(imr | 0x40));    /* mask IRQ6 */

    outp(0x0A, 0x06);                           /* mask ch2 */
    outp(0x0C, 0x00);                           /* clear byte-pointer ff */
    outp(0x0B, 0x46);                           /* mode: single, write, +, ch2 */
    outp(0x04, (unsigned char)(addr & 0xFF));
    outp(0x04, (unsigned char)(addr >> 8));
    outp(0x81, page);                           /* ch2 page (bits 16-23) */
    outp(0x05, (unsigned char)(cnt & 0xFF));
    outp(0x05, (unsigned char)(cnt >> 8));
    outp(0x0A, 0x02);                           /* unmask ch2 */

    outp(0x3F2, 0x1C);                          /* DOR: motor0, DMA gate, /reset */

    if (!wait_cmd()) { rc = -1; goto done; } outp(0x3F5, 0x46);
    if (!wait_cmd()) { rc = -2; goto done; } outp(0x3F5, 0x00);
    if (!wait_cmd()) { rc = -3; goto done; } outp(0x3F5, 0x00);
    if (!wait_cmd()) { rc = -4; goto done; } outp(0x3F5, 0x00);
    if (!wait_cmd()) { rc = -5; goto done; } outp(0x3F5, 0x01);
    if (!wait_cmd()) { rc = -6; goto done; } outp(0x3F5, 0x02);
    if (!wait_cmd()) { rc = -7; goto done; } outp(0x3F5, 0x01);
    if (!wait_cmd()) { rc = -8; goto done; } outp(0x3F5, 0x1B);
    if (!wait_cmd()) { rc = -9; goto done; } outp(0x3F5, 0xFF);

    for (i = 0; i < 7; i++) {
        if (!wait_res()) { rc = -20 - i; goto done; }
        res[i] = (unsigned char) inp(0x3F5);
    }
    if ((res[0] & 0xC0) != 0) rc = -30;
done:
    outp(0x3F2, 0x0C);                          /* motor off */
    outp(0x21, imr);                            /* restore IRQ6 */
    return rc;
}

int main(void)
{
    volatile unsigned char __far *hma = (unsigned char __far *) MK_FP(HMA_SEG, HMA_OFF);
    unsigned char res[7];
    int rc, i, match, sig;

    printf("flopdma - floppy DMA into the HMA (phys 0x100000)\r\n");

    if (!a20_enable_verify()) { printf("A20 will not hold - aborting (no DMA)\r\n"); return 1; }
    printf("A20: enabled + verified (no wrap)\r\n");

    if (bios_read(golden) != 0) { printf("INT13 golden read FAILED\r\n"); return 1; }
    printf("golden : "); for (i = 0; i < 8; i++) printf("%02X ", golden[i]); printf("\r\n");

    for (i = 0; i < 512; i++) hma[i] = 0xC3;     /* sentinel: tells us if DMA wrote */
    printf("HMA pre : "); for (i = 0; i < 8; i++) printf("%02X ", hma[i]); printf("\r\n");

    rc = fdc_dma_read(0x100000UL, res);
    printf("fdc_rc=%d ST0=%02X ST1=%02X ST2=%02X (%s)\r\n",
           rc, res[0], res[1], res[2], (res[0] & 0xC0) == 0 ? "normal" : "error");

    printf("HMA post: "); for (i = 0; i < 8; i++) printf("%02X ", hma[i]); printf("\r\n");
    match = 1; for (i = 0; i < 512; i++) if (hma[i] != golden[i]) { match = 0; break; }
    sig = (hma[510] == 0x55 && hma[511] == 0xAA);
    printf("55AA at 510: %s ; memcmp golden: %s\r\n", sig ? "YES" : "no", match ? "MATCH" : "DIFFER");
    printf("%s\r\n", (rc == 0 && match)
        ? "RESULT: PASS - floppy DMA landed a sector at phys 0x100000, CPU read it back"
        : "RESULT: FAIL - see HMA post bytes");
    return 0;
}
