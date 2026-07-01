/*============================================================================
 * cache_init.c - INIT recognize + lazy seed glue for the caching blob
 *
 * Two entry points the cache_head trampolines call, mirroring the EMS blob's
 * ems_detect_level / ems_autostart split:
 *
 *   cache_detect_board(tier) - the stub's INIT detect-thunk target. I/O-ONLY
 *       board recognition (bd_detect, reused from the board JIT): pure port
 *       round-trips + ROM-signature, no manager state and NO mover, so it is
 *       safe at CONFIG.SYS INIT (the mover hangs the kernel there, ems_head
 *       #64/#66). Returns nonzero iff a board answers, so the stub keeps the
 *       blob resident; with no board the whole blob is reclaimed.
 *
 *   cache_seed() - driven by the resident XMS engine on the FIRST XMS call,
 *       once g_xfer is up and the engine has wired the cache_seam mover pair
 *       and poked the search window. Sizes the board's contiguous linear extent
 *       above the motherboard extended top and stashes base/size for the engine
 *       to splice into the EMB free list as a SLOW extent (fast-first placement
 *       then falls out of the existing address-sorted first-fit).
 *
 * INIT-only recognition + lazy mover-sizing is the reconciliation of the design
 * note's "prober at INIT" (§9) with the lazy-init reality: recognize at INIT
 * over I/O, size lazily over the mover. Lives in the SEPARATE caching blob.
 *============================================================================*/
#if defined(__WATCOMC__)
#if defined(__clang__)
/* clangd may parse this target-only block with __WATCOMC__ injected but lacks
 * Open Watcom's header path; declare the intrinsics it would miss. wcc uses the
 * real <i86.h> (it never defines __clang__), mirroring the cache_abi.h far shim. */
extern void _disable(void);
extern void _enable(void);
#else
#include <i86.h>                                 /* _disable / _enable (cli/sti)  */
#endif
#include "board.h"
#include "ck_hal.h"                              /* io_read_byte / io_write_byte  */
#include "cache_detect.h"
#include "cache_abi.h"

extern struct cache_cfg g_cache_cfg;             /* cache_seam.c (cache_abi.h)    */

/* INIT recognition result, blob-internal. */
const board_descriptor_t *g_cache_bd = 0;        /* board recognized at INIT      */

int cache_detect_board(int tier)
{
    g_cache_bd = bd_detect(tier);
#if defined(CACHE_FORCE_BOARD)
    /* Test override (no real board needed): force the board-found path so the
     * residency footprint and the lazy recognize->probe->register->QueryFree
     * path can be exercised under an emulator. Build the cache blob with
     * -dCACHE_FORCE_BOARD (CACHE_XCFLAGS in build_loadhigh.sh). */
    (void) tier;
    return 1;
#else
    return g_cache_bd != 0;
#endif
}

/*----------------------------------------------------------------------------
 * SEED-time latency calibration (ISA_BOARD_MEMORY.md §12)
 *
 * Once the extent is sized, time a fixed bulk copy over the FAST pool and over
 * the BOARD extent and compare per-byte cost, so the static "slow extent" tag
 * becomes a MEASURED verdict on whether tiering is worthwhile. Advisory only in
 * Phase 1 (fast-first is already automatic via the address-sorted first-fit);
 * Phase 2's migrate-on-Lock consumes speed_class.
 *
 * Calibration, not detection: runs ONLY on confirmed-real, already-sized memory.
 * Two sizes per extent isolate the per-byte slope from the per-call mover
 * overhead (slope = t(BIG) - t(SMALL) cancels the fixed setup), so the
 * board/fast ratio is independent of how heavy the borrowed g_xfer path is.
 * Timed under cli against the PIT, so the BIOS tick can't jitter the count; the
 * copy thunk is IF-preserving for exactly this reason. One-time, on the first
 * XMS call, riding the same lazy g_xfer window as cache_probe_extent.
 *--------------------------------------------------------------------------*/
#define BENCH_SMALL   512UL      /* small sample: copy this many bytes/rep   */
#define BENCH_BIG    4096UL      /* big sample:   copy this many bytes/rep   */
#define BENCH_REP      16        /* reps/sample (more PIT counts -> less noise) */

/* PIT ch0 read-back latch: count is the live system-timer counter, decremented
 * at 1.193182 MHz. Latch (cmd 0x00 = latch ch0), then read lo,hi from 0x40. */
static unsigned int pit_read(void)
{
    unsigned char lo, hi;
    io_write_byte(0x43, 0x00);
    lo = io_read_byte(0x40);
    hi = io_read_byte(0x40);
    return (unsigned int) lo | ((unsigned int) hi << 8);
}

/* Time BENCH_REP borrowed-mover copies of `len` bytes dst<-src under cli; the
 * count returned is PIT ticks elapsed (counter counts DOWN, hence c0-c1). */
static unsigned int bench_copy(unsigned long dst, unsigned long src, unsigned int len)
{
    unsigned int c0, c1, k;
    g_cache_cfg.bench_dst = dst;
    g_cache_cfg.bench_src = src;
    g_cache_cfg.bench_len = len;
    _disable();
    c0 = pit_read();
    for (k = 0; k < BENCH_REP; ++k)
        g_cache_cfg.copy();                 /* IF-preserving thunk -> stays cli */
    c1 = pit_read();
    _enable();
    return (unsigned int) ((c0 - c1) & 0xFFFFU);
}

/* Measure board vs fast per-byte cost and record an advisory speed_class. The
 * arithmetic (slope subtraction + ratio classification) lives in the host-tested
 * cache_classify (cache_detect.c); here we only gather the four PIT samples. */
static void cache_calibrate(void)
{
    g_cache_cfg.speed_class = SPEED_UNKNOWN;
    g_cache_cfg.speed_x256  = 0;

    /* Need a real fast reference (>=1 MB extended pool) and a board extent with
     * room for two non-overlapping BIG blocks; below that there is nothing to
     * measure. (No "return" -- fall through so the trace postcard still fires.) */
    if (g_cache_cfg.fast_base_kb >= 1024UL &&
        (unsigned long) g_cache_cfg.size_kb * 1024UL >= 2UL * BENCH_BIG) {
        unsigned long fastb  = g_cache_cfg.fast_base_kb * 1024UL;
        unsigned long boardb = g_cache_cfg.base_kb      * 1024UL;
        unsigned int  tf_s, tf_b, tb_s, tb_b, ratio;

        /* Warm-up: the first borrowed-mover call pays a one-time cost (the
         * unreal/LOADALL mover's initial entry; on an emulator, the JIT
         * compiling this path), which would otherwise inflate the first timed
         * sample. Run one untimed copy to absorb it. */
        (void) bench_copy(fastb, fastb + BENCH_BIG, (unsigned int) BENCH_BIG);

        /* Intra-extent copies (block0 <- block1, block1 = +BENCH_BIG): both
         * operands stay inside the same extent so each sample reflects it only. */
        tf_s = bench_copy(fastb,  fastb  + BENCH_BIG, (unsigned int) BENCH_SMALL);
        tf_b = bench_copy(fastb,  fastb  + BENCH_BIG, (unsigned int) BENCH_BIG);
        tb_s = bench_copy(boardb, boardb + BENCH_BIG, (unsigned int) BENCH_SMALL);
        tb_b = bench_copy(boardb, boardb + BENCH_BIG, (unsigned int) BENCH_BIG);

        g_cache_cfg.speed_class = cache_classify(tf_s, tf_b, tb_s, tb_b, &ratio);
        g_cache_cfg.speed_x256  = ratio;
    }

#if defined(CACHE_TRACE)
    /* E5 <ratio_lo> <ratio_hi> <class>: advisory calibration postcard, emitted on
     * EVERY path (incl. SPEED_UNKNOWN) so a trace run is positive proof the
     * calibration executed -- a too-coarse host reads back E5 00 00 00. */
    io_write_byte(0x80, 0xE5); io_write_byte(0xE9, 0xE5);
    io_write_byte(0x80, (unsigned char) (g_cache_cfg.speed_x256 & 0xFF));
    io_write_byte(0xE9, (unsigned char) (g_cache_cfg.speed_x256 & 0xFF));
    io_write_byte(0x80, (unsigned char) (g_cache_cfg.speed_x256 >> 8));
    io_write_byte(0xE9, (unsigned char) (g_cache_cfg.speed_x256 >> 8));
    io_write_byte(0x80, g_cache_cfg.speed_class);
    io_write_byte(0xE9, g_cache_cfg.speed_class);
#endif
}

/* Engine has wired g_cache_cfg.peek/poke and the [base,max] window; size the
 * extent over the borrowed mover and hand size_kb back through the same struct.
 * When an extent exists, calibrate its speed (advisory) before returning. */
void cache_seed(void)
{
    g_cache_cfg.board_pages = 0;
    g_cache_cfg.size_kb = cache_probe_extent(g_cache_cfg.base_kb, g_cache_cfg.max_kb);
    /* A single-block (<= CACHE_STEP_KB) hit is not a usable linear board extent: on a
     * 286 the borrowed word-mover can self-alias -- block 1 wraps onto the anchor, so
     * the walk stops after one block WHEREVER it starts (proven on 86Box: the 64 KB
     * "extent" tracked base_kb from 1024 to 1088) -- and a lone block also just catches
     * the HMA. Reject it so a bank-switched board (§8) is not pre-empted by a phantom
     * extent; the board's own move path is real-mode frame copies, not this mover. A
     * genuine linear board spans many blocks and survives. */
    if (g_cache_cfg.size_kb <= CACHE_STEP_KB) g_cache_cfg.size_kb = 0;
    if (g_cache_cfg.size_kb) {
        cache_calibrate();                       /* linear board -> slow XMS extent (#79) */
    } else if (g_cache_bd != 0) {
        /* A board answered detection but has NO linear extent above the motherboard
         * top: it is bank-switched (its RAM is reachable only through the UMA page
         * frame). Size its installed 16 KB pages and report them so the engine can
         * register a bank-switched XMS page pool (XMS-from-EMS-board, §8). */
        g_cache_cfg.board_pages = bd_count_pages(g_cache_bd);
        g_cache_cfg.board_frame = g_cache_bd->frame_seg;
    }
}
#endif
