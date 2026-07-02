/*============================================================================
 * xms_board_move.c - windowed Move for XMS-from-EMS-board (Phase 4, §8)
 *
 * A bank-switched board's 16 KB pages have no linear address; they are reached
 * only through a UMA page frame. So the XMS Move over a board-backed EMB walks
 * the transfer in <=16 KB page-bounded chunks: bank-switch the board page into
 * the frame window, then copy between the frame and the other endpoint. This is
 * the increment-1 core -- board <-> conventional only; board <-> extended (the
 * mover for the ext side) and Lock-migrate are increment 2.
 *
 * Two target/host-split seams mirror ems_board_map + ems_conv_read/write:
 *   xb_bank        - map a board page into frame window 0
 *   xb_frame_copy  - copy between the frame and the other (linear) endpoint
 * On the DOS target they drive the real board + a far-pointer frame copy; on the
 * host they drive a simulated board array so a Move is byte-verifiable without
 * hardware. The walk itself is common. Board code (board.c) is only resident in
 * the CACHE blob, so this whole TU is guarded to that build (and the host).
 *============================================================================*/
#include "board.h"

#if !defined(__WATCOMC__) || defined(XMM_CACHE)

/* Open Watcom's `far` is unknown to clang-based IDE tooling; neutralise it so the
 * editor can parse the target branch. The real wcc build never defines __clang__. */
#if defined(__clang__) && !defined(far)
#define far
#endif

#if defined(__WATCOMC__)
/*--- DOS target: real board + far-pointer frame copy -----------------------*/
#if !defined(__clang__)
#include <dos.h>                         /* MK_FP */
#endif

/* IF-preserving single-OUT (matches ems_board.c's ems_bank_out): port in DX. */
void xb_out(unsigned int port, unsigned char val);
#pragma aux xb_out = "pushf" "cli" "out dx,al" "popf" parm [dx] [al];

/* Map board `page` into frame window 0. Native window = bd_window_for_seg(frame):
 * the fast single-OUT path for consecutive/high-offset, else the JIT primitive
 * (AST/Kingston), exactly as ems_board_map.
 *
 * Patch-in-place (docs/JIT_FRAGMENTS.md, Workstream B): the walk banks a new
 * page every <=16 KB chunk, so on the JIT families the primitive is
 * synthesized ONCE per (bd, window) into a persistent buffer and each
 * subsequent chunk re-applies only the page slots (bd_page_repatch, 1-3
 * bytes) before the call. SMC invariant: the indirect call through xb_prim
 * per invocation IS the prefetch flush -- never fall through into the buffer. */
static unsigned char             xb_mapbuf[64];
static const board_descriptor_t *xb_map_bd = 0;   /* buffer synthesized for... */
static int                       xb_map_win = -1; /* ...this (bd, window)      */

static void xb_bank(const board_descriptor_t *bd, unsigned int frame_seg, unsigned int page)
{
    int          nw = bd_window_for_seg(bd, frame_seg);
    unsigned int port, val;
    if (nw < 0) return;
    if (bd_map_io(bd, (unsigned char) nw, page, &port, &val)) {
        xb_out(port, (unsigned char) val);
    } else {
        if (xb_map_bd != bd || xb_map_win != nw) {
            if (bd_synthesize_map(bd, xb_mapbuf, (unsigned char) nw, page) == 0)
                return;
            xb_map_bd = bd; xb_map_win = nw;
        } else if (!bd_page_repatch(bd, xb_mapbuf, page)) {
            return;
        }
        ((void (*)(void))(void *) xb_mapbuf)();        /* IF-preserving primitive */
    }
}

/* Copy `len` bytes between frame_seg:within and the linear `other_lin`. Conventional
 * endpoint (other_is_ext==0): byte far-copy, real-mode addressable. Extended endpoint
 * (>1 MB): the mapped frame IS the staging buffer -- copy between its linear address
 * and other_lin through the engine's mover, wired in increment 4. Byte far-copy; the
 * rep-movsw fast path is a later increment. */
static void xb_frame_copy(unsigned int frame_seg, unsigned int within,
                          unsigned long other_lin, int to_board, int other_is_ext,
                          unsigned int len)
{
    unsigned char far *bp;         /* NB: one `far` per declarator -- `far *bp, *op` */
    unsigned char far *op;         /* would leave op NEAR (segment truncated). */
    unsigned int i;
    if (other_is_ext) {
        /* The other endpoint is extended memory (>1 MB), not real-mode addressable.
         * The CACHE blob reaches g_xfer only through the borrowed-mover thunk, so
         * copy through the xb_ext_copy seam (cache_move.c: cfg->copy per chunk); the
         * engine has A20 up around the whole far-call. */
        extern void xb_ext_copy(unsigned long frame_lin, unsigned long other_lin,
                                int to_board, unsigned int len);
        unsigned long frame_lin = (unsigned long) frame_seg * 16UL + within;
        xb_ext_copy(frame_lin, other_lin, to_board, len);
        return;
    }
    bp = (unsigned char far *) MK_FP(frame_seg, within);
    op = (unsigned char far *)
        MK_FP((unsigned int)(other_lin >> 4), (unsigned int)(other_lin & 0x0FUL));
    if (to_board) for (i = 0; i < len; i++) bp[i] = op[i];
    else          for (i = 0; i < len; i++) op[i] = bp[i];
}

#else
/*--- host simulation: a board-page array reached through the seams ----------*/
#include <string.h>
extern unsigned char *gxfer_test_mem(void);            /* the g_xfer host model */

#define XB_SIM_PAGES 64u                                /* 1 MB of simulated board */
static unsigned char sim_board[XB_SIM_PAGES][16384];
static unsigned char sim_win_page;                      /* board page in window 0 */

static void xb_bank(const board_descriptor_t *bd, unsigned int frame_seg, unsigned int page)
{
    (void) bd; (void) frame_seg;
    sim_win_page = (unsigned char) page;                /* single-window MVP */
}

/* The board side stays in sim_board (NOT the flat g_xfer model, which frame_seg<<4
 * would alias into low conv); the other endpoint is the g_xfer model at other_lin.
 * conv vs ext is a no-op distinction on the host: both are the single flat model. */
static void xb_frame_copy(unsigned int frame_seg, unsigned int within,
                          unsigned long other_lin, int to_board, int other_is_ext,
                          unsigned int len)
{
    unsigned char *bp = sim_board[sim_win_page] + within;
    unsigned char *op = gxfer_test_mem() + other_lin;
    (void) frame_seg; (void) other_is_ext;
    if (to_board) memcpy(bp, op, len); else memcpy(op, bp, len);
}

void xms_board_host_reset(void)
{
    memset(sim_board, 0, sizeof sim_board);
    sim_win_page = 0;
}
unsigned char *xms_board_host_page(unsigned int page)
{
    return (page < XB_SIM_PAGES) ? sim_board[page] : 0;
}
#endif

/*--- common chunk walk ------------------------------------------------------*
 * For each <=16 KB page-bounded chunk: map the board page, copy through window 0.
 * to_board: 1 = other->board, 0 = board->other. boff = byte offset in the EMB. */
void xms_board_move_walk(const board_descriptor_t *bd, unsigned int frame_seg,
                         unsigned int board_page, unsigned long boff,
                         unsigned long other_lin, int to_board, int other_is_ext,
                         unsigned long len)
{
    while (len > 0) {
        unsigned int  page   = board_page + (unsigned int)(boff >> 14);   /* /16384 */
        unsigned int  within = (unsigned int)(boff & 0x3FFFUL);
        unsigned long chunk  = 16384UL - within;
        if (chunk > len) chunk = len;
        xb_bank(bd, frame_seg, page);
        xb_frame_copy(frame_seg, within, other_lin, to_board, other_is_ext, (unsigned int) chunk);
        boff      += chunk;
        other_lin += chunk;
        len       -= chunk;
    }
}

#endif /* !__WATCOMC__ || XMM_CACHE */
