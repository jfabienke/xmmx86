/*============================================================================
 * cache_move.c - windowed XMS Move in the caching blob (Phase 4, §8)
 *
 * The resident engine can't call xms_board_move_walk directly: the walk lives in
 * this board-conditional blob (a separate base-0 segment), reachable only by the
 * far-call ABI (CACHE_OFF_MOVE). The engine marshals a Move into g_cache_cfg.mv_*
 * and far-calls the blob; cache_move_entry (cache_head.asm) switches to the blob
 * stack and calls cache_board_move(), which drives the walk. The board descriptor
 * and frame come from the blob's own INIT recognition (g_cache_bd, cache_init.c),
 * so the engine marshals only the per-Move params.
 *
 * The ext-side copy reaches >1 MB through the SAME borrowed mover the SEED probe
 * uses: xb_ext_copy (the seam xms_board_move.c calls for an extended endpoint)
 * loads cfg->bench_* and calls cfg->copy() -- the engine's g_xfer thunk -- per
 * <=16 KB chunk. No mover lives in the blob. Lives in the SEPARATE caching blob.
 *============================================================================*/
#if defined(__WATCOMC__)
#include "board.h"
#include "cache_abi.h"
#include "xms_board.h"

extern struct cache_cfg          g_cache_cfg;   /* cache_seam.c (cache_abi.h)     */
extern const board_descriptor_t *g_cache_bd;    /* cache_init.c - board at INIT    */

/* Ext-side seam for xms_board_move.c: copy `len` (<=16 KB) between the mapped
 * frame's linear address and the extended endpoint, via the borrowed mover. The
 * engine has A20 up (it brackets the whole far-call). to_board: 1 = ext->frame. */
void xb_ext_copy(unsigned long frame_lin, unsigned long other_lin,
                 int to_board, unsigned int len)
{
    if (g_cache_cfg.mv_rc) return;               /* a prior chunk refused: abort the walk */
    if (to_board) { g_cache_cfg.bench_dst = frame_lin; g_cache_cfg.bench_src = other_lin; }
    else          { g_cache_cfg.bench_dst = other_lin; g_cache_cfg.bench_src = frame_lin; }
    g_cache_cfg.bench_len = len;
    if (g_cache_cfg.copy == 0) { g_cache_cfg.mv_rc = -1; return; }   /* seam unwired */
    /* Pre-poison copy_rc = -1 so if cache_copy_thunk hits .cp_busy (all slots
     * full) and returns without running cache_copy_c, the failure is caught. */
    g_cache_cfg.copy_rc = -1;
    g_cache_cfg.copy();          /* engine: copy_rc = g_xfer_copy_lin(bench_dst,bench_src,bench_len) */
    if (g_cache_cfg.copy_rc) g_cache_cfg.mv_rc = -1;   /* mover refused: fail the Move loud */
}

/* CACHE_OFF_MOVE target: run the Move the engine marshalled into g_cache_cfg. */
void cache_board_move(void)
{
    if (g_cache_bd == 0) { g_cache_cfg.mv_rc = -1; return; }
    xms_board_move_walk(g_cache_bd, g_cache_bd->frame_seg,
                        g_cache_cfg.mv_page, g_cache_cfg.mv_boff,
                        g_cache_cfg.mv_other, (int) g_cache_cfg.mv_toboard,
                        (int) g_cache_cfg.mv_ext, g_cache_cfg.mv_len);
}
#endif
