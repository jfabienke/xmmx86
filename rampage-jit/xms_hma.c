/*============================================================================
 * xms_hma.c - XMS High Memory Area manager
 *
 * The HMA is the single ~64 KB region at FFFF:0010..FFFF:FFFF reachable in real
 * mode once A20 is enabled. Exactly one owner at a time. /HMAMIN arbitration
 * lets a large user (typically DOS=HIGH) win the HMA over a small TSR: an
 * application requesting fewer bytes than HMAMIN is denied (0x92). A TSR/driver
 * passes DX=FFFFh ("give me all of it") and bypasses HMAMIN.
 *============================================================================*/

#include "xms.h"
#if defined(__WATCOMC__)
#include <dos.h>

/* XMS 3.0 VDISK detection (VCPI Appendix A.2): check BOTH INT 19h handler
 * segment + 0012h for "VDISK V" (7 bytes) AND physical 0x100003 (FFFF:0013)
 * for "VDISK" (5 bytes). Reconciles both records using the larger first-free
 * boundary so conflicting records never expose VDISK-owned RAM (CR1). */
static int vdisk_sig_at(unsigned int seg, unsigned int off)
{
    const unsigned char __far *p = (const unsigned char __far *) MK_FP(seg, off);
    return (p[0] == 'V' && p[1] == 'D' && p[2] == 'I' && p[3] == 'S' && p[4] == 'K');
}

static int vdisk_int19_sig_at(unsigned int seg, unsigned int off)
{
    const unsigned char __far *p = (const unsigned char __far *) MK_FP(seg, off);
    return (p[0] == 'V' && p[1] == 'D' && p[2] == 'I' && p[3] == 'S' &&
            p[4] == 'K' && p[5] == ' ' && p[6] == 'V');
}

/* Returns 1 if VDISK detected (setting *free_base_kb to reconciled first-free
 * KB >= 1088, or 0xFFFFFFFFUL if invalid), 0 if absent, -1 if A20 enter/leave
 * failed (fail-closed MR3/CR1). Always checks BOTH VCPI Appendix A.2 locations. */
int xms_hma_vdisk_info(unsigned long *free_base_kb)
{
    const unsigned int __far *ivt19 = (const unsigned int __far *) MK_FP(0x0000u, 0x0019u * 4u);
    unsigned int seg19 = ivt19[1];
    int found19 = 0, found_boot = 0;
    unsigned long fkb19 = 0UL, fkb_boot = 0UL, fkb = 0UL;

    if (seg19 != 0u && vdisk_int19_sig_at(seg19, 0x0012u)) {
        /* VCPI Appendix A.2: 24-bit linear first-free address at seg19:002Ch */
        const unsigned char __far *p = (const unsigned char __far *) MK_FP(seg19, 0x002Cu);
        unsigned long addr = (unsigned long) p[0]
                           | ((unsigned long) p[1] << 8)
                           | ((unsigned long) p[2] << 16);
        fkb19 = (addr >= 0x100000UL) ? ((addr + 1023UL) >> 10) : 0xFFFFFFFFUL;
        found19 = 1;
    }
    {
        int saved_a20 = 0;
        unsigned char a20err = 0;
        if (!xms_a20_move_enter(&saved_a20, &a20err)) return -1;
        if (vdisk_sig_at(0xFFFFu, 0x0013u)) {
            /* VCPI Appendix A.2: 16-bit first-free KB at 10001Eh (FFFF:002Eh) */
            const unsigned char __far *p = (const unsigned char __far *) MK_FP(0xFFFFu, 0x002Eu);
            unsigned long kb = (unsigned long) p[0] | ((unsigned long) p[1] << 8);
            fkb_boot = (kb >= 1024UL) ? kb : 0xFFFFFFFFUL;
            found_boot = 1;
        }
        if (!xms_a20_move_leave(saved_a20, &a20err)) return -1;
    }
    if (!found19 && !found_boot) {
        if (free_base_kb) *free_base_kb = 0UL;
        return 0;
    }
    if (found19 && found_boot) {
        if (fkb19 == 0xFFFFFFFFUL || fkb_boot == 0xFFFFFFFFUL)
            fkb = 0xFFFFFFFFUL;
        else
            fkb = (fkb19 > fkb_boot) ? fkb19 : fkb_boot;
    } else {
        fkb = found19 ? fkb19 : fkb_boot;
    }
    if (fkb != 0xFFFFFFFFUL && fkb < 1088UL) fkb = 1088UL;
    if (free_base_kb) *free_base_kb = fkb;
    return 1;
}

int xms_hma_vdisk_present(void)
{
    return xms_hma_vdisk_info(0);
}
#endif

static int          g_hma_exists = 0;
static int          g_hma_alloc  = 0;
static unsigned int g_hmamin_kb  = XMS_DEFAULT_HMAMIN_KB;

#if defined(__WATCOMC__)
#pragma code_seg ("_ITEXT", "ITEXT")    /* copydown (#66): init-only */
#endif
void xms_hma_init(unsigned int hmamin_kb, int hma_exists)
{
    g_hmamin_kb  = hmamin_kb;
    g_hma_exists = hma_exists ? 1 : 0;
    g_hma_alloc  = 0;
}
#if defined(__WATCOMC__)
#pragma code_seg ("_TEXT", "CODE")
#endif

int          xms_hma_exists(void) { return g_hma_exists; }
#ifndef XMM_ENGINE
int          xms_hma_in_use(void) { return g_hma_alloc; }
unsigned int xms_hma_size(void)   { return XMS_HMA_SIZE; }
#endif

int xms_hma_request(unsigned int bytes, unsigned char *err)
{
    if (!g_hma_exists) { if (err) *err = XMS_ERR_HMA_NOT_EXIST; return 0; }   /* 0x90 */
    if (g_hma_alloc)   { if (err) *err = XMS_ERR_HMA_IN_USE;    return 0; }   /* 0x91 */
#if defined(__WATCOMC__)
    {
        int vd = xms_hma_vdisk_present();
        if (vd > 0) { if (err) *err = XMS_ERR_VDISK; return 0; }             /* 0x81 */
        if (vd < 0) { if (err) *err = XMS_ERR_A20;   return 0; }             /* 0x82 fail-closed */
    }
#endif
    if (bytes != XMS_HMA_REQUEST_ALL) {      /* applications are HMAMIN-gated */
        if ((unsigned long) bytes < (unsigned long) g_hmamin_kb * 1024UL) {
            if (err) *err = XMS_ERR_HMAMIN;                                   /* 0x92 */
            return 0;
        }
    }
    g_hma_alloc = 1;
    if (err) *err = 0;
    return 1;
}

int xms_hma_release(unsigned char *err)
{
    if (!g_hma_alloc) { if (err) *err = XMS_ERR_HMA_NOT_ALLOC; return 0; }    /* 0x93 */
    g_hma_alloc = 0;
    if (err) *err = 0;
    return 1;
}

void xms_get_version(unsigned int *ver, unsigned int *rev, int *hma)
{
    if (ver) *ver = XMS_VERSION_BCD;
    if (rev) *rev = XMS_INTERNAL_REV;
    if (hma) *hma = g_hma_exists;
}
