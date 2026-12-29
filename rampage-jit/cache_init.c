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
 * cache_uma_pin (#73): mint writable UMA out of the board at INIT.
 *
 * The load-high blocker was never the relocation (complete since #67) but the
 * rig: no machine in reach presents free writable UMA at DEVICE= INIT. A
 * bank-switched board IS such a rig once asked: map board pages into the frame
 * and leave them mapped -- the frame is real-mode UMA, so uma_find's probe then
 * finds genuinely writable paragraphs and the existing HIGH path does the rest.
 *
 * Policy: pin the TOP TWO installed pages into frame windows 2+3 (a 32 KB
 * claim at frame_seg + 0x800). Window 0 stays the exclusive property of the
 * count walk and the Phase 4 windowed Move; window 1 stays free. THE PINNED
 * WINDOW REGISTERS MUST NEVER BE WRITTEN AGAIN -- the engine and the UMBs live
 * behind them. The pinned pages are excluded from the XMS pool via pin_pool
 * (stub -> engine boot header -> cfg), and SEED must not re-run the count walk
 * (it would write signatures over the live engine through window 0's alias).
 *
 * Everything here is I/O + real-mode frame pokes: INIT-safe (no mover, #64/#66).
 * Returns (pool_pages << 16) | claim_seg, or 0 = no pin (no board, no direct
 * map primitive, frame below A000, fewer than 4 windows, or < 3 pages).
 *--------------------------------------------------------------------------*/
unsigned long cache_uma_pin(int tier)
{
    const board_descriptor_t *bd;
    unsigned int cnt, port2, val2, port3, val3;

    if (!cache_detect_board(tier)) return 0;
    bd = g_cache_bd;
    if (bd == 0) return 0;                 /* CACHE_FORCE_BOARD without a real board */
    if (bd->frame_seg < 0xA000u) return 0; /* no UMA frame to pin into              */
    if (bd_frame_excluded(bd->frame_seg)) return 0; /* honor /EXCLUDE=              */
    if (bd->window_count < 4) return 0;    /* need W2+W3 clear of the walk's W0     */

    cnt = bd_count_pages(bd);              /* frame pokes only: INIT-safe           */
    if (cnt < 3u) return 0;                /* >= 1 pool page + the 2 pinned         */

    /* Direct-map primitive only (bd_map_io computes port+val; boards that need
     * the JIT emitter -- AST/Kingston -- simply don't pin, by design for now). */
    if (!bd_map_io(bd, 2, cnt - 2u, &port2, &val2)) return 0;
    if (!bd_map_io(bd, 3, cnt - 1u, &port3, &val3)) return 0;
    io_write_byte(port2, (unsigned char) val2);
    io_write_byte(port3, (unsigned char) val3);

    /* Scrub the count walk's signature residue at each pinned page's offset 0:
     * a sig of 0x55 next to stale 0xAA would read as an option-ROM header and
     * make uma_find skip the claim (#71's 55AA pre-check). */
    *(volatile unsigned char __far *) MK_FP(bd->frame_seg + 0x800u, 0) = 0;
    *(volatile unsigned char __far *) MK_FP(bd->frame_seg + 0x800u, 1) = 0;
    *(volatile unsigned char __far *) MK_FP(bd->frame_seg + 0xC00u, 0) = 0;
    *(volatile unsigned char __far *) MK_FP(bd->frame_seg + 0xC00u, 1) = 0;

    return ((unsigned long)(cnt - 2u) << 16)
         | (unsigned long)(bd->frame_seg + 0x800u);   /* claim = window 2 start */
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
/* Smaller 8 KB total sample (2048 B x 4 reps) stays well under PIT Mode 3's
 * 27.46 ms wrap period even on a 6 MHz 286 ISA card and keeps CLI < 10 ms. */
#define BENCH_SMALL   256UL      /* small sample: copy this many bytes/rep   */
#define BENCH_BIG    2048UL      /* big sample:   copy this many bytes/rep   */
#define BENCH_REP       4        /* reps/sample                              */

static unsigned int ci_irq_save_cli(void);
#pragma aux ci_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void ci_irq_restore(unsigned int f);
#pragma aux ci_irq_restore = "push ax" "popf" parm [ax];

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

/* Time BENCH_REP borrowed-mover copies of `len` bytes dst<-src under cli;
 * preserves caller IF via pushf/popf instead of forcing STI. */
static unsigned int bench_copy(unsigned long dst, unsigned long src, unsigned int len)
{
    unsigned int c0, c1, k, flags;
    g_cache_cfg.bench_dst = dst;
    g_cache_cfg.bench_src = src;
    g_cache_cfg.bench_len = len;
    flags = ci_irq_save_cli();
    c0 = pit_read();
    for (k = 0; k < BENCH_REP; ++k)
        g_cache_cfg.copy();                 /* IF-preserving thunk -> stays cli */
    c1 = pit_read();
    ci_irq_restore(flags);
    return (unsigned int) ((c0 - c1) & 0xFFFFU);
}

/* Measure board vs fast per-byte cost and record an advisory speed_class. The
 * arithmetic (slope subtraction + ratio classification) lives in the host-tested
 * cache_classify (cache_detect.c); here we only gather the four PIT samples. */
static void cache_calibrate(void)
{
    g_cache_cfg.speed_class = SPEED_UNKNOWN;
    g_cache_cfg.speed_x256  = 0;

    /* Need >= 2*BENCH_BIG (4 KB) of OWNED fast pool AND >= 2*BENCH_BIG of board
     * extent so calibration copies never write past our owned fast extent (N2). */
    if (g_cache_cfg.fast_base_kb >= 1024UL &&
        (unsigned long) g_cache_cfg.fast_size_kb * 1024UL >= 2UL * BENCH_BIG &&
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
    /* The probe borrows the engine's mover through peek/poke; both are now
     * fail-loud (a refused copy reads as open bus, xms_emb.c cache_peek_c) and
     * the engine PROVES the mover before driving this seed (cache_drive_seed),
     * so a mover failure yields size_kb == 0 here -- never a phantom extent.
     * (The 2026-07-01 "64 KB self-alias" was exactly that failure mode: an
     * unproven mover no-op'd every copy and the scratch word echoed one block.) */
    g_cache_cfg.size_kb = cache_probe_extent(g_cache_cfg.base_kb, g_cache_cfg.max_kb);
    if (g_cache_cfg.size_kb) {
        cache_calibrate();                       /* linear board -> slow XMS extent (#79) */
    } else if (g_cache_cfg.pin_pool && g_cache_bd != 0) {
        /* Board-backed UMA is pinned (#73): the INIT-time cache_uma_pin already
         * counted the installed pages, and the TOP TWO now hold the live engine
         * and UMBs (mapped at windows 2+3). Use the relayed pool count verbatim
         * and DO NOT run the count walk -- it writes signatures to every page
         * through window 0, which aliases the pinned pages' RAM. */
        g_cache_cfg.board_pages = g_cache_cfg.pin_pool;
        g_cache_cfg.board_frame = g_cache_bd->frame_seg;
    } else if (g_cache_bd != 0) {
        /* A board answered detection but has NO linear extent above the motherboard
         * top: it is bank-switched (its RAM is reachable only through the UMA page
         * frame). Size its installed 16 KB pages and report them so the engine can
         * register a bank-switched XMS page pool (XMS-from-EMS-board, §8). */
        g_cache_cfg.board_pages = bd_count_pages(g_cache_bd);
        g_cache_cfg.board_frame = g_cache_bd->frame_seg;
#if defined(CACHE_TRACE)
        /* E7 <count>: seed-time page-count postcard (count <= 0xFF here; a
         * 128-page board reads E7 80). Pairs with board_detect.c's E6 break
         * postcard to make the driver-context walk observable. */
        io_write_byte(0x80, 0xE7); io_write_byte(0xE9, 0xE7);
        io_write_byte(0x80, (unsigned char) g_cache_cfg.board_pages);
        io_write_byte(0xE9, (unsigned char) g_cache_cfg.board_pages);
        /* Board-RAM stash (postcard-less rigs): D1 A7 <lo> <hi> at max_page
         * offset 8 = the count exactly as written into cfg->board_pages.
         * boardmap `dump` reads it back post-mortem. */
        {
            const board_descriptor_t *sb = g_cache_bd;
            io_write_byte((unsigned int)(sb->io_base), (unsigned char)(sb->max_page | sb->attr_byte));
            *(volatile unsigned char __far *) MK_FP(sb->frame_seg,  8) = 0xD1;
            *(volatile unsigned char __far *) MK_FP(sb->frame_seg,  9) = 0xA7;
            *(volatile unsigned char __far *) MK_FP(sb->frame_seg, 10) = (unsigned char)(g_cache_cfg.board_pages & 0xFF);
            *(volatile unsigned char __far *) MK_FP(sb->frame_seg, 11) = (unsigned char)(g_cache_cfg.board_pages >> 8);
            io_write_byte((unsigned int)(sb->io_base), sb->unmap_value);
        }
#endif
    }
}
#endif
