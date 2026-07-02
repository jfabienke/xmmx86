/*============================================================================
 * xmshigh.c - XMMX86 residency probe: is the ENGINE resident HIGH (UMA)?
 *
 * The #73 load-high demo verifier. INT 2Fh AX=4310h returns the STUB's entry
 * (ES:BX) -- the stub stays low BY DESIGN in both modes (it is the 158 B
 * conventional residue), so the 4310h segment is NOT a high indicator. The
 * truth lives in the stub header: `eng_entry` (far ptr to the engine) at
 * stub_seg:001Ah (xmmx86.asm header, after dd link / dw attr / dw strategy /
 * dw interrupt / 8-char name / rh_off / rh_seg / old_2f). HIGH placement
 * repoints it at UMB:0000 (segment >= A000h); LOW fallback leaves it in
 * conventional memory.
 *
 * Guards: verifies an XMS driver answers 4300h AND the stub header carries the
 * XMMX86 device name ("XMSXXXX0" / "EMMXXXX0") before trusting offset 1Ah --
 * on HIMEM or another driver it reports "not XMMX86" instead of garbage.
 *
 * Output: one verdict line (HIGH seg / LOW seg / not XMMX86). Exit code 0 iff
 * HIGH -- so FDAUTO can branch on it. Build: wcl -ms -0 -bt=dos xmshigh.c
 *============================================================================*/
#include <stdio.h>
#include <string.h>
#include <dos.h>

int main(void)
{
    union REGS r;
    struct SREGS sr;
    unsigned int  stub_seg, eng_seg, eng_off;
    unsigned char far *hdr;
    char name[9];
    int i;

    r.x.ax = 0x4300; int86(0x2F, &r, &r);
    if (r.h.al != 0x80) { printf("xmshigh: no XMS driver (AL=%02X)\n", r.h.al); return 2; }

    r.x.ax = 0x4310; int86x(0x2F, &r, &r, &sr);
    stub_seg = sr.es;

    hdr = (unsigned char far *) MK_FP(stub_seg, 0);
    for (i = 0; i < 8; i++) name[i] = (char) hdr[0x0A + i];
    name[8] = '\0';
    if (strcmp(name, "XMSXXXX0") != 0 && strcmp(name, "EMMXXXX0") != 0) {
        printf("xmshigh: stub %04X name '%s' -- not XMMX86, no eng_entry to read\n",
               stub_seg, name);
        return 2;
    }

    eng_off = (unsigned int) (hdr[0x1A] | ((unsigned int) hdr[0x1B] << 8));
    eng_seg = (unsigned int) (hdr[0x1C] | ((unsigned int) hdr[0x1D] << 8));

    if (eng_seg >= 0xA000u) {
        printf("xmshigh: HIGH -- engine at %04X:%04X (stub %04X low)\n",
               eng_seg, eng_off, stub_seg);
        return 0;
    }
    printf("xmshigh: LOW -- engine at %04X:%04X (stub %04X)\n",
           eng_seg, eng_off, stub_seg);
    return 1;
}
