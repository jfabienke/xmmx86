/*============================================================================
 * uma_io.c - UMA probe primitives for the scanner
 *
 * DOS target: real far-pointer reads + a non-destructive write/read-back
 * probe. Host: a simulated 0xA0000-0xFFFFF address space so the classifier
 * can be unit-tested deterministically.
 *============================================================================*/

#include "umamap.h"

#if defined(__WATCOMC__)
#include <i86.h>   /* MK_FP */

unsigned char uma_read(unsigned int seg, unsigned int off)
{
    unsigned char far *p = (unsigned char far *)MK_FP(seg, off);
    return *p;
}

/* Non-destructive RAM test: write the complement, read it back, restore.
 * A dummy access to a different address between write and read-back defeats
 * bus-capacitance false positives (floating bus reading back the last write).
 * NOTE: not interrupt-guarded; the UMA addresses probed are not normally
 * touched by ISRs. Harden with CLI on the bench if needed. */
int uma_probe_writable(unsigned int seg)
{
    /* `p` MUST be volatile: without it, an optimizing build (-os) folds the
     * read-back `rd = *p` into the just-stored `probe` (it can't see the
     * separate `guard` pointer aliasing `p`), so the read is elided and every
     * block -- even open bus -- reports "writable". That silently misclassified
     * all empty UMA as UMA_RAM, so the chipset UMB provisioner found 0 candidates
     * on a real SCAT (confirmed on 86Box: 0x49=FF read but probe=writable). */
    volatile unsigned char far *p = (volatile unsigned char far *)MK_FP(seg, 0);
    volatile unsigned char far *guard = (volatile unsigned char far *)MK_FP(0x0040, 0);
    unsigned char orig  = *p;
    unsigned char probe = (unsigned char)(orig ^ 0xFF);
    unsigned char rd;

    *p = probe;
    (void)*guard;          /* flush the bus so a float can't echo `probe` */
    rd = *p;
    *p = orig;             /* restore */
    return (rd == probe) ? 1 : 0;
}

#else /* ---- host simulation ---- */

static unsigned char sim[0x60000];          /* 0xA0000 .. 0xFFFFF */
static unsigned char sim_wr[UMA_BLOCKS];    /* per-16K writable flag */

static unsigned long lin(unsigned int seg, unsigned int off)
{
    return ((unsigned long)seg << 4) + off - 0xA0000UL;
}

unsigned char uma_read(unsigned int seg, unsigned int off)
{
    unsigned long a = lin(seg, off);
    return (a < 0x60000UL) ? sim[a] : 0xFF;
}

int uma_probe_writable(unsigned int seg)
{
    int idx = (int)((seg - UMA_FIRST_SEG) / UMA_BLOCK_PARA);
    return (idx >= 0 && idx < UMA_BLOCKS) ? sim_wr[idx] : 0;
}

void umasim_reset(void)
{
    unsigned long i;
    for (i = 0; i < 0x60000UL; i++) sim[i] = 0xFF;   /* empty = open bus */
    for (i = 0; i < UMA_BLOCKS; i++) sim_wr[i] = 0;
}

void umasim_set_ram(unsigned int seg, int blocks)
{
    int idx = (int)((seg - UMA_FIRST_SEG) / UMA_BLOCK_PARA), k;
    for (k = 0; k < blocks; k++)
        if (idx + k >= 0 && idx + k < UMA_BLOCKS) sim_wr[idx + k] = 1;
}

void umasim_set_rom(unsigned int seg, unsigned int kb)
{
    unsigned long base = lin(seg, 0);
    unsigned int  len512 = (kb * 1024u) / 512u;       /* size in 512B units */
    unsigned long n = (unsigned long)len512 * 512u, i;
    unsigned char sum = 0;
    sim[base + 0] = 0x55;
    sim[base + 1] = 0xAA;
    sim[base + 2] = (unsigned char)len512;
    for (i = 3; i + 1 < n; i++) sim[base + i] = 0;
    for (i = 0; i + 1 < n; i++) sum = (unsigned char)(sum + sim[base + i]);
    sim[base + n - 1] = (unsigned char)(0x100 - sum); /* 8-bit checksum -> 0 */
}

#endif
