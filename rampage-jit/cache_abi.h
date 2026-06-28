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

/* The struct uses the Watcom-only `far` keyword and is exercised only in the
 * target blob; host builds need just the offsets above. */
#if defined(__WATCOMC__)
struct cache_cfg {
    unsigned int (far *peek)(unsigned long phys);            /* engine writes */
    void         (far *poke)(unsigned long phys, unsigned int val); /* engine writes */
    unsigned long base_kb;                                   /* engine writes */
    unsigned long max_kb;                                    /* engine writes */
    unsigned long size_kb;                                   /* SEED writes; engine reads */
};
#endif

#endif /* CACHE_ABI_H */
