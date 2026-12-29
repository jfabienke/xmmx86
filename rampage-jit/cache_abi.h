/*============================================================================
 * cache_abi.h - the cross-blob ABI between the resident XMS engine and the
 *               separate, board-conditional caching blob
 *
 * The blob publishes a fixed entry table at its base (cache_head.asm); the
 * resident engine targets these by offset. Only three slots are fixed ABI:
 *
 *   off 0  CACHE_OFF_SEED    far-call: size the slow extent (engine-driven)
 *   off 3  CACHE_OFF_DETECT  far-call: INIT keep/reclaim (AX != 0 iff a board)
 *   off 6  CACHE_OFF_CFGPTR  word: near offset of `g_cache_cfg` within the blob
 *
 * Everything else travels through the cache_cfg struct (whose offset the engine
 * reads from CACHE_OFF_CFGPTR), so the struct layout is free to evolve without
 * disturbing the fixed offsets. Before driving SEED the engine, on the first XMS
 * call (g_xfer up):
 *   - writes peek/poke = FAR pointers to its own word-mover thunks (the blob
 *     carries no mover; cache_seam calls back through these);
 *   - writes base_kb/max_kb = the [base, bound] search window;
 *   then far-calls SEED, and reads size_kb back (0 => no usable extent).
 *============================================================================*/
#ifndef CACHE_ABI_H
#define CACHE_ABI_H

/* Open Watcom's `far` keyword is unknown to clang-based IDE tooling (clangd),
 * which may parse this header with __WATCOMC__ defined; neutralize it there so
 * the editor sees a near struct. The real wcc build never defines __clang__. */
#if defined(__clang__) && !defined(far)
#define far
#endif

#define CACHE_OFF_SEED    0
#define CACHE_OFF_DETECT  3
#define CACHE_OFF_CFGPTR  6
#define CACHE_OFF_MOVE    8   /* far-call: windowed XMS Move over a bank-switched board */
#define CACHE_OFF_UMAPIN  11  /* far-call (INIT, I/O+frame only): detect + pin the board's
                               * top two pages into frame windows 2+3 as writable UMA for
                               * the stub's load-high claim (#73). AL = tier in; returns
                               * DX:AX = (pool_pages << 16) | claim_seg, 0 = no pin. */

/* speed_class: the advisory tiering verdict from the SEED-time latency probe
 * (ISA_BOARD_MEMORY.md §12). Recorded only; Phase 1 takes no action on it
 * (fast-first is already automatic via the address-sorted first-fit), Phase 2's
 * migrate-on-Lock consumes it. */
#define SPEED_UNKNOWN     0   /* not measured (board too small, or zero slope)   */
#define SPEED_COMPARABLE  1   /* < ~1.25x motherboard -> tiering not worthwhile  */
#define SPEED_SLOW        2   /* ~1.25-2x slower                                 */
#define SPEED_VERYSLOW    3   /* >= ~2x slower -> tiering clearly worthwhile     */

/* The struct uses the Watcom-only `far` keyword and is exercised only in the
 * target blob; host builds need just the offsets above. The engine finds it via
 * CACHE_OFF_CFGPTR and accesses fields by name through that far pointer, so the
 * field order is free to evolve. */
#if defined(__WATCOMC__)
struct cache_cfg {
    unsigned int (far *peek)(unsigned long phys);            /* engine writes: word read  */
    void         (far *poke)(unsigned long phys, unsigned int val); /* engine writes: word write */
    void         (far *copy)(void);                          /* engine writes: bulk g_xfer of bench_* */
    unsigned long base_kb;                                   /* engine writes: board (slow) extent base */
    unsigned long max_kb;                                    /* engine writes: probe search bound */
    unsigned long size_kb;                                   /* SEED writes:   probed extent size */
    unsigned long fast_base_kb;                              /* engine writes: fast pool base (latency ref) */
    unsigned long fast_size_kb;                              /* engine writes: owned fast pool length (N2) */
    unsigned long bench_dst;                                 /* SEED writes:   copy() dst linear */
    unsigned long bench_src;                                 /* SEED writes:   copy() src linear */
    unsigned int  bench_len;                                 /* SEED writes:   copy() byte count */
    unsigned int  speed_x256;                                /* SEED writes:   board/fast per-byte ratio x256 */
    unsigned char speed_class;                               /* SEED writes:   SPEED_* (engine reads) */
    /* Phase 4 windowed Move (XMS-from-EMS-board, §8). The engine marshals a Move
     * into these before far-calling CACHE_OFF_MOVE; the blob's cache_board_move
     * reads them and drives xms_board_move_walk (the board descriptor + frame come
     * from the blob's own g_cache_bd). The ext side reuses copy()/bench_* per chunk. */
    unsigned long mv_boff;                                   /* engine writes: byte offset within the board EMB */
    unsigned long mv_other;                                  /* engine writes: the other (conv/ext) linear endpoint */
    unsigned long mv_len;                                    /* engine writes: byte count */
    unsigned int  mv_page;                                   /* engine writes: first board page of the EMB */
    unsigned char mv_toboard;                                /* engine writes: 1 = other->board, 0 = board->other */
    unsigned char mv_ext;                                    /* engine writes: 1 = other endpoint is extended (>1 MB) */
    /* Phase 4 registration (§8): when SEED finds a board that answers detection but
     * has NO linear extent (size_kb==0), it is bank-switched -- SEED sizes its pages
     * and reports them here for the engine to register as an XMS page pool. */
    unsigned int  board_pages;                               /* SEED writes: installed board pages (0 = linear/none) */
    unsigned int  board_frame;                               /* SEED writes: the board's UMA page-frame segment */
    /* Borrowed-mover result plumbing. The mover can legitimately REFUSE a copy
     * (g_xfer returns nonzero: unproven fast path, >1 MB without a >1 MB mover) --
     * and a refused copy that goes unnoticed is how the 2026-07-01 phantom-extent
     * bug happened. copy_rc carries each cfg->copy() verdict back from the engine;
     * mv_rc accumulates it across a windowed-Move walk (engine zeroes both before
     * the CACHE_OFF_MOVE far-call and fails the Move loud if mv_rc is set after). */
    int           copy_rc;                                   /* engine writes: last copy() g_xfer rc (0 = ok) */
    int           mv_rc;                                     /* blob writes: nonzero = an ext-side chunk copy failed */
    /* Board-backed UMA pinning (#73): when the INIT-time CACHE_OFF_UMAPIN call pinned
     * the board's top pages into frame windows as the stub's load-high claim, the
     * engine relays the INIT-counted POOL page count here (stub -> engine boot header
     * offset 12 -> this field). Nonzero => SEED must use it verbatim and MUST NOT run
     * the count walk: the walk writes signatures through window 0 to every page, and
     * the pinned top pages now hold the live engine/UMBs (aliased at windows 2+3). */
    unsigned int  pin_pool;                                  /* engine writes: pool pages when pinned (0 = not pinned) */
};
#endif

#endif /* CACHE_ABI_H */
