/*============================================================================
 * ems_conv.c - conventional / page-frame byte-access seam for 57h
 *
 * The EMS mover (ems_move.c) reads and writes bytes at real-mode seg:off
 * addresses -- conventional memory directly, and expanded memory through a
 * page-frame window after the manager maps the board page in. On the DOS target
 * that is a plain far-pointer copy. On the host we simulate a conventional
 * address space AND make the four page-frame windows reflect whichever board
 * page is currently mapped there (via ems_window_board_page), so a move can be
 * verified for data integrity end-to-end without hardware.
 *============================================================================*/

#include "ems.h"

#if defined(__WATCOMC__)
#include <i86.h>   /* MK_FP */

void ems_conv_read(unsigned int seg, unsigned int off, void *dst, unsigned int n)
{
    unsigned char far *s = (unsigned char far *)MK_FP(seg, off);
    unsigned char *d = (unsigned char *)dst;
    unsigned int i;
    for (i = 0; i < n; i++) d[i] = s[i];
}

void ems_conv_write(unsigned int seg, unsigned int off, const void *src, unsigned int n)
{
    unsigned char far *d = (unsigned char far *)MK_FP(seg, off);
    const unsigned char *s = (const unsigned char *)src;
    unsigned int i;
    for (i = 0; i < n; i++) d[i] = s[i];
}

#else /* ---- host simulation ---- */

#include <string.h>

#define SIM_CONV_BYTES   0xA0000u   /* 640 KB conventional sim (full)        */
#define SIM_BOARD_PAGES  16u        /* simulated 16 KB board pages (256 KB)  */

static unsigned char sim_conv[SIM_CONV_BYTES];
static unsigned char sim_board[SIM_BOARD_PAGES][EMS_PAGE_SIZE];

/* resolve seg:off to a sim cell. Frame-window accesses redirect to the board
 * page currently mapped in that window; everything else is conventional. */
static unsigned char *cell(unsigned int seg, unsigned int off)
{
    unsigned int frame = ems_frame_segment();

    if (frame != 0 && seg >= frame && seg < frame + EMS_PHYS_PAGES * 0x400u) {
        unsigned int  window = (seg - frame) / 0x400u;
        unsigned int  board  = ems_window_board_page((unsigned char) window);
        unsigned long within = (unsigned long)(seg - frame - window * 0x400u) * 16u + off;
        if (board < SIM_BOARD_PAGES && within < EMS_PAGE_SIZE)
            return &sim_board[board][within];
        return 0;
    }
    {
        unsigned long lin = (unsigned long)seg * 16u + off;
        if (lin < SIM_CONV_BYTES) return &sim_conv[lin];
    }
    return 0;
}

void ems_conv_read(unsigned int seg, unsigned int off, void *dst, unsigned int n)
{
    unsigned char *d = (unsigned char *)dst;
    unsigned int i;
    for (i = 0; i < n; i++) {
        unsigned char *c = cell(seg, (unsigned int)(off + i));
        d[i] = c ? *c : 0;
    }
}

void ems_conv_write(unsigned int seg, unsigned int off, const void *src, unsigned int n)
{
    const unsigned char *s = (const unsigned char *)src;
    unsigned int i;
    for (i = 0; i < n; i++) {
        unsigned char *c = cell(seg, (unsigned int)(off + i));
        if (c) *c = s[i];
    }
}

void ems_conv_host_reset(void)
{
    memset(sim_conv, 0, sizeof sim_conv);
    memset(sim_board, 0, sizeof sim_board);
}

#endif
