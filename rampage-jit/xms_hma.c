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

/* XMS 3.0 VDISK detection (VCPI Appendix A.2): check INT 19h handler segment +
 * 0012h for "VDISK" and (when A20 is enabled) physical 0x100003 (FFFF:0013,
 * offset 03h of boot block at 100000h - N1) for "VDISK". */
static int vdisk_sig_at(unsigned int seg, unsigned int off)
{
    const unsigned char __far *p = (const unsigned char __far *) MK_FP(seg, off);
    return (p[0] == 'V' && p[1] == 'D' && p[2] == 'I' && p[3] == 'S' && p[4] == 'K');
}

/* Returns 1 if VDISK detected, 0 if absent, -1 if A20 failed (fail-closed MR3). */
int xms_hma_vdisk_present(void)
{
    const unsigned int __far *ivt19 = (const unsigned int __far *) MK_FP(0x0000u, 0x0019u * 4u);
    unsigned int seg19 = ivt19[1];
    int found = 0;
    if (seg19 != 0u && vdisk_sig_at(seg19, 0x0012u)) return 1;
    {
        int saved_a20 = 0;
        unsigned char a20err = 0;
        if (!xms_a20_move_enter(&saved_a20, &a20err)) return -1;
        if (vdisk_sig_at(0xFFFFu, 0x0013u)) found = 1;
        if (!xms_a20_move_leave(saved_a20, &a20err)) return -1;
    }
    return found;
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
int          xms_hma_in_use(void) { return g_hma_alloc; }
unsigned int xms_hma_size(void)   { return XMS_HMA_SIZE; }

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
