/*============================================================================
 * xms_board.h - windowed Move seam for XMS-from-EMS-board (Phase 4, §8)
 *
 * The chunk walk (xms_board_move.c) that services an XMS Move over a board-backed
 * EMB by windowing the board's 16 KB pages through the UMA frame. Guarded to the
 * CACHE-blob build (+ the host tests); a board-less / non-CACHE build carries none.
 *============================================================================*/
#ifndef XMS_BOARD_H
#define XMS_BOARD_H

#include "board.h"

/* Walk a Move between a board-backed EMB (contiguous run from board_page, at byte
 * offset boff) and a linear endpoint (other_lin). to_board: 1 = other->board.
 * other_is_ext: the other endpoint is extended memory (>1 MB, reached via the mover
 * with A20 up) vs. conventional (real-mode far pointer). The caller brackets A20 when
 * other_is_ext. It is an explicit flag, NOT sniffed from other_lin>=1 MB, because a
 * conventional HMA target (FFFF:xxxx) is also >=1 MB yet is far-pointer-addressable. */
void xms_board_move_walk(const board_descriptor_t *bd, unsigned int frame_seg,
                         unsigned int board_page, unsigned long boff,
                         unsigned long other_lin, int to_board, int other_is_ext,
                         unsigned long len);

#if !defined(__WATCOMC__)
/* Host-only board simulation hooks (test_xms_emb.c). */
void           xms_board_host_reset(void);
unsigned char *xms_board_host_page(unsigned int page);
#endif

#endif /* XMS_BOARD_H */
