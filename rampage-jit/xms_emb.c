/*============================================================================
 * xms_emb.c - XMS extended-memory-block manager (handle table + allocator)
 *
 * A KB-granular first-fit allocator with coalescing over the linear extended
 * pool, plus the handle table and the EMB API (fn 08h-0Fh). Block moves (0Bh)
 * validate uniformly, resolve both endpoints to 24-bit linear addresses, and
 * transfer through the g_xfer backend -- the CPU-native LOADALL/unreal mover on
 * the DOS target, a memmove over host model arrays off-target (so the move logic is
 * byte-verifiable). Handles are 1-based; handle 0 in a move = conventional
 * memory (offset is a far pointer). Lock returns the linear == physical address
 * (286: no paging).
 *
 * Bring-up scope (correctness-first): no compaction yet -- a grow-realloc that
 * cannot extend in place fails 0xA0 even if total free is sufficient but
 * fragmented. The DOS backend is the CPU-native mover (286 LOADALL / 386 unreal),
 * proven per-machine by the self-test; there is no INT 15h/87h fallback.
 *============================================================================*/

#include "xms.h"
#include "ext_mem.h"
#include "gxfer.h"            /* g_xfer_copy_lin: the CPU-dispatched mover */
#include "cache_abi.h"        /* SPEED_* classes (host-safe; struct is __WATCOMC__-gated) */
/* Metadata/allocator mutations run with IF=0 inside xmmeng.asm (.d16/.d32);
 * only xms_emb_move (0Bh) runs with caller IF=1 and brackets resolve() below. */
#if defined(__WATCOMC__)
static unsigned int emb_irq_save_cli(void);
#pragma aux emb_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void emb_irq_restore(unsigned int f);
#pragma aux emb_irq_restore = "push ax" "popf" parm [ax];
#define EMB_LOCK_DECL unsigned int emb_flags
#define EMB_LOCK()    (emb_flags = emb_irq_save_cli())
#define EMB_UNLOCK()  emb_irq_restore(emb_flags)
#else
#define EMB_LOCK_DECL int emb_flags_unused
#define EMB_LOCK()    do { (void)emb_flags_unused; } while (0)
#define EMB_UNLOCK()  do { (void)0; } while (0)
#endif
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
#include "board.h"            /* board_descriptor_t: the resident board bookkeeping (Phase 4) */
#endif
#if !defined(__WATCOMC__)     /* the windowed Move + host sim: host only (target far-calls the blob) */
#include "xms_board.h"        /* xms_board_move_walk / xms_board_host_* (Phase 4) */
#endif

#define EMB_NONE  0xFFFFFFFFUL

/*--- handle table + free list ----------------------------------------------*/
typedef struct {
    unsigned char used;
    unsigned char lock;
    unsigned char busy;                /* active Move pin count (CR4 IRQ safety)     */
    unsigned long base_kb;             /* linear KB; 0 (poison) when on_board       */
    unsigned long size_kb;             /* byte size in KB (a multiple of 16 on board)*/
#if !defined(__WATCOMC__) || defined(XMM_CACHE)   /* XMS-from-EMS-board (Phase 4): host + */
    unsigned char on_board;            /* the CACHE-blob target (the walk far-calls the   */
    unsigned int  board_page;          /* blob; the bookkeeping below is resident engine).*/
#endif
} emb_handle_t;

typedef struct {
    unsigned long base_kb;
    unsigned long size_kb;
} emb_extent_t;

#define EMB_FREE_MAX (XMS_MAX_HANDLES + 4)

static emb_handle_t  g_h[XMS_MAX_HANDLES];
static unsigned int  g_nh = 0;
static emb_extent_t  g_free[EMB_FREE_MAX];
static int           g_freen = 0;
static unsigned long g_pool_base = 0;   /* KB (used by the host move model) */
static unsigned long g_pool_end  = 0;   /* KB: base + installed size (fn 88h ECX) */

/* RAM-board caching (Phase 2) fast/slow boundary: the lowest board base, set in
 * xms_emb_add_slow (which then bumps g_pool_end to the board TOP, erasing it).
 * The free list is PARTITIONED here -- extent_free never coalesces across it --
 * so every free extent, hence every allocation, is wholly fast (< boundary) or
 * wholly slow (>= boundary), never straddling. On a non-board target build the
 * symbol is absent and TIER_SPLIT collapses to 0 (plain coalescing, zero cost). */
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
static unsigned long g_slow_base_kb = 0;   /* 0 = no board registered */
#define TIER_SPLIT(j)  ((g_slow_base_kb != 0) && ((j) == g_slow_base_kb))
/* g_board_speed_class: advisory tiering verdict the SEED-time probe measured (set
 * in cache_drive_seed); migrate-on-Lock acts only when the board is genuinely
 * slower. Non-static -- the host test reads it via extern. */
unsigned char g_board_speed_class = SPEED_UNKNOWN;
#define MIGRATE_WORTHWHILE(c) ((c) == SPEED_SLOW || (c) == SPEED_VERYSLOW)
#else
#define TIER_SPLIT(j)  0
#endif

/*--- free-extent allocator -------------------------------------------------*/
static unsigned long extent_alloc(unsigned long kb)
{
    int i, j;
    if (kb == 0) return 0;                       /* zero-length: reserve nothing */
    for (i = 0; i < g_freen; i++) {
        if (g_free[i].size_kb >= kb) {
            unsigned long base = g_free[i].base_kb;
            g_free[i].base_kb += kb;
            g_free[i].size_kb -= kb;
            if (g_free[i].size_kb == 0) {
                for (j = i; j < g_freen - 1; j++) g_free[j] = g_free[j + 1];
                g_freen--;
            }
            return base;
        }
    }
    return EMB_NONE;
}

static void extent_free(unsigned long base, unsigned long size)
{
    int i, pos;
    if (size == 0) return;
    pos = g_freen;
    for (i = 0; i < g_freen; i++) {
        if (g_free[i].base_kb > base) { pos = i; break; }
    }

    /* Merge directly into an adjacent extent before requiring a new slot
     * (never across TIER_SPLIT). Prevents OOB write at full fragmentation. */
    if (pos > 0 &&
        g_free[pos - 1].base_kb + g_free[pos - 1].size_kb == base &&
        !TIER_SPLIT(base)) {
        g_free[pos - 1].size_kb += size;
        if (pos < g_freen &&
            g_free[pos - 1].base_kb + g_free[pos - 1].size_kb == g_free[pos].base_kb &&
            !TIER_SPLIT(g_free[pos].base_kb)) {
            g_free[pos - 1].size_kb += g_free[pos].size_kb;
            for (i = pos; i < g_freen - 1; i++) g_free[i] = g_free[i + 1];
            g_freen--;
        }
        return;
    }
    if (pos < g_freen &&
        base + size == g_free[pos].base_kb &&
        !TIER_SPLIT(g_free[pos].base_kb)) {
        g_free[pos].base_kb = base;
        g_free[pos].size_kb += size;
        return;
    }

    if (g_freen >= (int)EMB_FREE_MAX) return;
    for (i = g_freen; i > pos; i--) g_free[i] = g_free[i - 1];
    g_free[pos].base_kb = base;
    g_free[pos].size_kb = size;
    g_freen++;
}

#if !defined(__WATCOMC__) || defined(XMM_CACHE)   /* Phase 4: host + CACHE-blob target */
/*--- board page pool (XMS-from-EMS-board, Phase 4) --------------------------*
 * A bank-switched board's 16 KB pages are NOT linear -- they cannot flow through
 * the extent allocator above (linear KB, partitioned at the tier boundary). They
 * get their own page-unit first-fit free list, structurally a clone of
 * extent_alloc/extent_free. Set up once from the detected board. This bookkeeping
 * is RESIDENT engine state on target (the CACHE build); the windowed Move itself
 * lives in the blob and is reached via board_move_dispatch -> CACHE_OFF_MOVE. */
static const board_descriptor_t *g_board_bd    = 0;   /* the bank-switched board   */
static unsigned int              g_board_frame = 0;   /* its UMA page-frame segment */

typedef struct { unsigned int first_page, page_count; } board_extent_t;
static board_extent_t g_bfree[EMB_FREE_MAX];
static int            g_bfreen = 0;

#define BOARD_NONE  0xFFFFu

static unsigned int board_alloc(unsigned int pages)   /* first-fit; BOARD_NONE if none */
{
    int i, j;
    if (pages == 0) return 0;
    for (i = 0; i < g_bfreen; i++) {
        if (g_bfree[i].page_count >= pages) {
            unsigned int first = g_bfree[i].first_page;
            g_bfree[i].first_page += pages;
            g_bfree[i].page_count -= pages;
            if (g_bfree[i].page_count == 0) {
                for (j = i; j < g_bfreen - 1; j++) g_bfree[j] = g_bfree[j + 1];
                g_bfreen--;
            }
            return first;
        }
    }
    return BOARD_NONE;
}

static void board_free(unsigned int first, unsigned int pages)  /* sorted insert + coalesce */
{
    int i, pos;
    if (pages == 0) return;
    pos = g_bfreen;
    for (i = 0; i < g_bfreen; i++) if (g_bfree[i].first_page > first) { pos = i; break; }
    if (pos > 0 && g_bfree[pos - 1].first_page + g_bfree[pos - 1].page_count == first) {
        g_bfree[pos - 1].page_count += pages;
        if (pos < g_bfreen &&
            g_bfree[pos - 1].first_page + g_bfree[pos - 1].page_count == g_bfree[pos].first_page) {
            g_bfree[pos - 1].page_count += g_bfree[pos].page_count;
            for (i = pos; i < g_bfreen - 1; i++) g_bfree[i] = g_bfree[i + 1];
            g_bfreen--;
        }
        return;
    }
    if (pos < g_bfreen && first + pages == g_bfree[pos].first_page) {
        g_bfree[pos].first_page = first;
        g_bfree[pos].page_count += pages;
        return;
    }
    if (g_bfreen >= (int)EMB_FREE_MAX) return;
    for (i = g_bfreen; i > pos; i--) g_bfree[i] = g_bfree[i - 1];
    g_bfree[pos].first_page = first; g_bfree[pos].page_count = pages; g_bfreen++;
}

/* Register the detected bank-switched board as an XMS page pool. */
void xms_board_pool_init(const board_descriptor_t *bd, unsigned int frame_seg,
                         unsigned int first_page, unsigned int n_pages)
{
    g_board_bd = bd; g_board_frame = frame_seg; g_bfreen = 0;
    if (n_pages > 0) { g_bfree[0].first_page = first_page; g_bfree[0].page_count = n_pages; g_bfreen = 1; }
}

/* Total / largest FREE board capacity in KB (for QueryFree). */
static unsigned long board_free_total_kb(void)
{
    int i; unsigned long t = 0;
    for (i = 0; i < g_bfreen; i++) t += (unsigned long) g_bfree[i].page_count * 16UL;
    return t;
}
static unsigned long board_free_largest_kb(void)
{
    int i; unsigned long m = 0;
    for (i = 0; i < g_bfreen; i++)
        if ((unsigned long) g_bfree[i].page_count * 16UL > m) m = (unsigned long) g_bfree[i].page_count * 16UL;
    return m;
}
#endif

static emb_handle_t *handle_get(unsigned int h)
{
    if (h >= 1 && h <= g_nh && g_h[h - 1].used) return &g_h[h - 1];
    return 0;
}

/*============================================================================
 * Block-move transfer: routed through g_xfer (the CPU-dispatched substrate).
 * On the host, EMB data lives in the single g_xfer model; xms_host_ext/conv
 * expose its extended-pool and conventional windows to the verifier.
 *============================================================================*/
#if !defined(__WATCOMC__)
unsigned char *xms_host_ext(void)  { return gxfer_test_mem() + g_pool_base * 1024UL; }
unsigned char *xms_host_conv(void) { return gxfer_test_mem(); }
#endif

/*============================================================================
 * EMB API
 *============================================================================*/
#if defined(__WATCOMC__)
#pragma code_seg ("_ITEXT", "ITEXT")    /* copydown (#66): init-only */
#endif
int xms_emb_init(unsigned long base_kb, unsigned long size_kb, unsigned int num_handles)
{
    unsigned int i;
    if (num_handles > XMS_MAX_HANDLES) num_handles = XMS_MAX_HANDLES;
    g_nh = num_handles;
    for (i = 0; i < XMS_MAX_HANDLES; i++) {
        g_h[i].used = 0; g_h[i].lock = 0; g_h[i].base_kb = 0; g_h[i].size_kb = 0;
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
        g_h[i].on_board = 0; g_h[i].board_page = 0;
#endif
    }
    g_pool_base = base_kb;
    g_pool_end  = base_kb + size_kb;
    g_freen = 0;
    if (size_kb > 0) {
        g_free[0].base_kb = base_kb;
        g_free[0].size_kb = size_kb;
        g_freen = 1;
    }
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
    g_slow_base_kb      = 0;             /* no board until add_slow registers one  */
    g_board_speed_class = SPEED_UNKNOWN; /* don't let a stale verdict fire migration */
#endif
#if !defined(__WATCOMC__) || defined(XMM_CACHE)   /* Phase 4 board pool reset */
    g_bfreen = 0; g_board_bd = 0; g_board_frame = 0;
#endif
    return 1;
}

#if defined(__WATCOMC__)
#pragma code_seg ("_TEXT", "CODE")
#endif

#if !defined(__WATCOMC__) || defined(XMM_CACHE)
/* Register an ISA RAM board as a slower XMS extent above the fast motherboard
 * pool (RAM-board caching, ISA_BOARD_MEMORY.md §6). The board's linear base must
 * lie at/above the fast pool end -- a hole between them is fine (the doc's
 * disjoint-extent case); extents never span it. Fast-first placement is then
 * automatic and free: the free list is address-sorted and the board sits above
 * motherboard RAM, so the existing first-fit serves the fast extent first and
 * spills to the board, and the existing mover reaches the board (linear).
 *
 * Residency: this is the registration primitive the caching hook calls (target,
 * gated XMM_CACHE) and host-test scaffolding (proves the resident allocator
 * handles a slow extent end-to-end). The substantial caching logic -- recognize,
 * probe -- stays in the SEPARATE, board-conditional blob (never linked into the
 * engine), so a board-less machine carries only the minimal hook below, not the
 * module. Returns 1, or 0 if the base overlaps the fast pool or the list is full. */
int xms_emb_add_slow(unsigned long base_kb, unsigned long size_kb)
{
    if (size_kb == 0)             return 1;          /* nothing to add */
    if (base_kb < g_pool_end)     return 0;          /* board must sit above fast RAM */
    if (g_freen >= (int)(XMS_MAX_HANDLES + 1)) return 0;

    if (g_slow_base_kb == 0 || base_kb < g_slow_base_kb)
        g_slow_base_kb = base_kb;                    /* set boundary BEFORE the insert, so */
    extent_free(base_kb, size_kb);                   /* extent_free won't coalesce a contiguous */
                                                     /* board onto the fast tail (TIER_SPLIT). */
    if (base_kb + size_kb > g_pool_end) g_pool_end = base_kb + size_kb;
    return 1;
}
#endif

#if defined(XMM_CACHE)
/*--- the minimal resident hook that drives the board-conditional caching blob --*
 * Engine-side seam for RAM-board caching. The substantial logic (recognize +
 * probe) lives in the separate blob the stub places only when a board is found;
 * a board-less machine pays only what is below. cache_drive_seed runs once, from
 * xmmeng.asm on the first XMS call, iff the stub placed a blob (boot_cache_seg
 * != 0). It runs in engine context (SS=DS=CS=engine) AFTER g_xfer is up. */
#include <dos.h>                         /* MK_FP / FP_SEG / FP_OFF */
/* cache_abi.h is now included unconditionally at the top of the file. */

#define CACHE_MAX_KB  8192UL             /* search bound above the fast pool (KB) */

/* The blob calls these back through cfg->peek/poke via the stack-switching far
 * thunks in xmmeng.asm, which enter here with engine SS=DS=CS. They bounce one
 * word through the resident mover, exactly as xmem_read16/write16 do (xmem.c is
 * not linked into the engine). A single DGROUP scratch word suffices -- the
 * probe is single-threaded and INIT-time. */
static unsigned char cseam_b2[2];
static unsigned long cseam_lin(const void __far *p)
{
    return ((unsigned long) FP_SEG(p) << 4) + (unsigned long) FP_OFF(p);
}
unsigned int cache_peek_c(unsigned long phys)
{
    /* The mover can REFUSE (rc != 0: fast path unproven, or no >1 MB mover). A
     * refused read MUST read as open bus, never as the scratch word's stale
     * contents -- otherwise a failing mover echoes the last poke back and the
     * extent probe sees a phantom "RAM block" at any address (the 2026-07-01
     * phantom-64KB bug: g_fast was 0 on a 0-ext machine, every copy no-op'd,
     * and the echo faked exactly one block). */
    if (g_xfer_copy_lin(cseam_lin(cseam_b2), phys, 2UL) != 0)
        return 0xFFFFu;                              /* refused -> open bus */
    return (unsigned int)(cseam_b2[0] | ((unsigned int) cseam_b2[1] << 8));
}
void cache_poke_c(unsigned long phys, unsigned int val)
{
    cseam_b2[0] = (unsigned char)(val & 0xFF);
    cseam_b2[1] = (unsigned char)(val >> 8);
    /* rc ignored deliberately: a refused write IS a dropped write (open-bus
     * semantics); the paired peek above is what fails loud. */
    g_xfer_copy_lin(phys, cseam_lin(cseam_b2), 2UL);
}

/* The blob's SEED-time latency probe drives a BULK copy through cfg->copy(); the
 * params ride the cfg struct so the parameterless thunk needs no arg marshaling
 * across the stack switch. The engine reads them through the far view it keeps of
 * the blob cfg (cseam_cfg, set in cache_drive_seed). */
static struct cache_cfg far *cseam_cfg = 0;
static unsigned int cseam_blob_seg = 0;   /* placed caching blob seg (Phase 4 move far-call) */
static unsigned int cseam_blob_off = 0;   /* placed caching blob base offset                */
void cache_copy_c(void)
{
    /* Carry the mover's verdict back through the cfg: the calibrate path only
     * degrades to SPEED_UNKNOWN on failure, but the Phase 4 windowed Move moves
     * REAL DATA through this seam (xb_ext_copy) -- a silent refusal there would
     * be silent corruption. */
    cseam_cfg->copy_rc = g_xfer_copy_lin(cseam_cfg->bench_dst, cseam_cfg->bench_src,
                                         (uint32_t) cseam_cfg->bench_len);
}

/* g_board_speed_class (the advisory tiering verdict) is defined below in the
 * broad RAM-board guard, so Phase 2's migrate-on-Lock -- which is NOT XMM_CACHE-
 * only -- and the host tests can see it. cache_drive_seed sets it (line below). */

/* Seam far pointers to the asm thunks, BUILT AT RUNTIME in xmmeng.asm: the
 * engine's placement segment (CS) is unknown at link time, so a compile-time far
 * pointer to the thunks is an invalid flat-model relocation. */
extern unsigned int (far *cseam_peek_fp)(unsigned long phys);
extern void         (far *cseam_poke_fp)(unsigned long phys, unsigned int val);
extern void         (far *cseam_copy_fp)(void);

int cache_drive_seed(unsigned int cache_seg, unsigned int cache_off, unsigned int pin_pool)
{
    unsigned int        cfg_off;
    struct cache_cfg far *cfg;
    void (far *seed)(void);

    /* The blob was relocated for cache_off, so its published cfg pointer is
     * already cache_off-relative and the entry jmps are PC-relative -- find both
     * through cache_off. */
    cfg_off = *(unsigned int far *) MK_FP(cache_seg, cache_off + CACHE_OFF_CFGPTR);
    cfg     = (struct cache_cfg far *) MK_FP(cache_seg, cfg_off);
    cseam_cfg = cfg;                     /* far view for cache_copy_c            */
    cseam_blob_seg = cache_seg;          /* stash for the Phase 4 move far-call  */
    cseam_blob_off = cache_off;

    cfg->peek         = cseam_peek_fp;   /* borrowed-mover seam (built in asm)   */
    cfg->poke         = cseam_poke_fp;
    cfg->copy         = cseam_copy_fp;
    /* Never probe the HMA (1024..1088 KB) OR top-down reserved motherboard RAM
     * between lowered INT 15h/88h and physical CMOS extended ceiling (N2)! */
    {
        unsigned long cmos_top = 1024UL + ext_mem_cmos_kb();
        unsigned long base = g_pool_end;
        if (base < 1088UL)   base = 1088UL;
        if (base < cmos_top) base = cmos_top;
        cfg->base_kb = base;
    }
    cfg->fast_base_kb = (g_pool_base < 1088UL) ? 1088UL : g_pool_base;
    cfg->fast_size_kb = (g_pool_end > cfg->fast_base_kb) ? (g_pool_end - cfg->fast_base_kb) : 0UL;
    /* ISA RAM boards AND 286/386SX systems have a 24-bit (16 MB = 16384 KB)
     * physical address ceiling regardless of instruction-set tier: clamp max_kb
     * on BOTH tier 1 and tier 2 so probing never wraps onto IVT 0000:0000 (N2)! */
    if (cfg->base_kb >= 16384UL) cfg->max_kb = 0UL;
    else if (CACHE_MAX_KB > 16384UL - cfg->base_kb) cfg->max_kb = 16384UL - cfg->base_kb;
    else cfg->max_kb = CACHE_MAX_KB;
    cfg->size_kb      = 0;
    cfg->board_pages  = 0;
    cfg->pin_pool     = pin_pool;
    cfg->speed_class  = SPEED_UNKNOWN;

    seed = (void (far *)(void)) MK_FP(cache_seg, cache_off + CACHE_OFF_SEED);
    {
        unsigned char a20err = 0;
        int saved_a20 = 0;
        if (!xms_a20_move_enter(&saved_a20, &a20err)) {
            cfg->size_kb     = 0;
            cfg->board_pages = 0;
            return 0;
        }
        if (!g_xfer_fast()) {
            unsigned int  sh;
            unsigned char se   = 0;
            unsigned long slin = 0;
            if (xms_emb_alloc(1UL, &sh, &se)) {
                if (xms_emb_lock(sh, &slin, &se)) {
                    g_xfer_self_test((uint32_t) slin);
                    xms_emb_unlock(sh, &se);
                }
                xms_emb_free(sh, &se);
            }
        }
        seed();                      /* blob probes + calibrates the board   */
        if (!xms_a20_move_leave(saved_a20, &a20err)) {
            cfg->size_kb     = 0;    /* propagate A20 restore failure (HR3)  */
            cfg->board_pages = 0;
            return 0;
        }
    }

    if (cfg->size_kb) {                  /* linear board -> slow XMS extent (#79) */
        xms_emb_add_slow(cfg->base_kb, cfg->size_kb);   /* register where the probe verified RAM */
        g_board_speed_class = (unsigned char) cfg->speed_class;  /* advisory; Phase 2 acts */
    } else if (cfg->board_pages) {       /* bank-switched board -> XMS page pool (§8) */
        /* The board descriptor + frame live in the blob (g_cache_bd); the engine's
         * board_move_dispatch far-calls the blob for the actual banking, so bd is 0
         * here -- only the page count + frame need registering. */
        xms_board_pool_init(0, cfg->board_frame, 0, cfg->board_pages);
    }
    return 1;
}
#endif

#if !defined(__WATCOMC__) || defined(XMM_CACHE)
/* Run one windowed board Move (XMS-from-EMS-board, §8). HOST: call the walk
 * directly (the walk + host sim are linked in). TARGET (CACHE blob placed): the
 * walk lives in the blob, so marshal the params into the blob cfg and far-call
 * CACHE_OFF_MOVE. The CALLER brackets A20 for an extended endpoint (so the Lock
 * migrate can fail-loud if A20 won't come up); this seam only moves bytes.
 * Returns 0 iff every chunk copied: the ext side rides the borrowed mover, which
 * can REFUSE (g_xfer rc != 0), and a refused data move must fail the XMS call,
 * never silently succeed with nothing moved. */
static int board_move_dispatch(unsigned int board_page, unsigned long boff,
                               unsigned long other_lin, int to_board,
                               int other_is_ext, unsigned long len)
{
#if defined(__WATCOMC__)
    static volatile unsigned char g_board_mv_busy = 0;
    void (far *mv)(void);
    unsigned int flags;
    int rc;
    if (cseam_cfg == 0 || cseam_blob_seg == 0) return -1;   /* blob not placed */
    flags = emb_irq_save_cli();
    if (g_board_mv_busy) {
        emb_irq_restore(flags);
        return -1;                                          /* non-reentrant blob cfg/stack */
    }
    g_board_mv_busy = 1;
    emb_irq_restore(flags);
    cseam_cfg->copy_rc    = 0;
    cseam_cfg->mv_rc      = 0;
    cseam_cfg->mv_page    = board_page;
    cseam_cfg->mv_boff    = boff;
    cseam_cfg->mv_other   = other_lin;
    cseam_cfg->mv_len     = len;
    cseam_cfg->mv_toboard = (unsigned char) to_board;
    cseam_cfg->mv_ext     = (unsigned char) other_is_ext;
    mv = (void (far *)(void)) MK_FP(cseam_blob_seg, cseam_blob_off + CACHE_OFF_MOVE);
    mv();                                                /* blob banks + copies through the frame */
    rc = cseam_cfg->mv_rc ? -1 : 0;
    flags = emb_irq_save_cli();
    g_board_mv_busy = 0;
    emb_irq_restore(flags);
    return rc;
#else
    xms_board_move_walk(g_board_bd, g_board_frame, board_page, boff,
                        other_lin, to_board, other_is_ext, len);
    return 0;                            /* host sim copies never refuse */
#endif
}
#endif

#if !defined(XMM_ENGINE) || XMM_TIER >= 2
/* Highest ending linear/physical byte address of the managed extended pool
 * (XMS 3.0 Fn 88h ECX is INCLUSIVE, e.g. 0x003FFFFF for 4 MB, 0xFFFFFFFF at 4 GB). */
unsigned long xms_emb_highest_addr(void)
{
    if (g_pool_end == 0UL) return 0UL;
    if (g_pool_end >= 0x00400000UL) return 0xFFFFFFFFUL;
    return g_pool_end * 1024UL - 1UL;
}
#endif

int xms_emb_query_free(unsigned long *largest_kb, unsigned long *total_kb)
{
    int i;
    unsigned long largest = 0, total = 0;
    EMB_LOCK_DECL;
    EMB_LOCK();
    for (i = 0; i < g_freen; i++) {
        total += g_free[i].size_kb;
        if (g_free[i].size_kb > largest) largest = g_free[i].size_kb;
    }
#if !defined(__WATCOMC__) || defined(XMM_CACHE)     /* Phase 4 board pool capacity */
    total += board_free_total_kb();                 /* bank-switched board capacity */
    if (board_free_largest_kb() > largest) largest = board_free_largest_kb();
#endif
    EMB_UNLOCK();
    if (largest_kb) *largest_kb = largest;
    if (total_kb)   *total_kb   = total;
    return 1;
}

int xms_emb_alloc(unsigned long size_kb, unsigned int *handle, unsigned char *err)
{
    unsigned int i;
    unsigned long base;
    EMB_LOCK_DECL;
    EMB_LOCK();
    for (i = 0; i < g_nh; i++) if (!g_h[i].used) break;
    if (i == g_nh) {
        EMB_UNLOCK();
        if (err) *err = XMS_ERR_NO_HANDLES; return 0;   /* 0xA1 */
    }

    if (size_kb == 0) {
        g_h[i].used = 1; g_h[i].lock = 0; g_h[i].busy = 0; g_h[i].base_kb = 0; g_h[i].size_kb = 0;
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
        g_h[i].on_board = 0;
#endif
        EMB_UNLOCK();
        if (handle) *handle = i + 1;
        if (err) *err = 0;
        return 1;
    }
    base = extent_alloc(size_kb);
    if (base == EMB_NONE) {
#if !defined(__WATCOMC__) || defined(XMM_CACHE)   /* Phase 4 inc 3: fast-first spill */
        if (g_bfreen > 0) {
            EMB_UNLOCK();
            return xms_emb_alloc_board(size_kb, handle, err);
        }
#endif
        EMB_UNLOCK();
        if (err) *err = XMS_ERR_NO_EXT_MEM; return 0;                        /* 0xA0 */
    }
    g_h[i].used = 1; g_h[i].lock = 0; g_h[i].busy = 0; g_h[i].base_kb = base; g_h[i].size_kb = size_kb;
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
    g_h[i].on_board = 0;
#endif
    EMB_UNLOCK();
    if (handle) *handle = i + 1;
    if (err) *err = 0;
    return 1;
}

#if !defined(__WATCOMC__) || defined(XMM_CACHE)   /* Phase 4: host + CACHE target */
int xms_emb_alloc_board(unsigned long size_kb, unsigned int *handle, unsigned char *err)
{
    unsigned int  i, pages, first;
    unsigned long p32;
    EMB_LOCK_DECL;
    if (size_kb > 0xFFFF0UL) {
        if (err) *err = XMS_ERR_NO_EXT_MEM;
        return 0;
    }
    p32 = (size_kb + 15UL) >> 4;
    if (p32 == 0UL) p32 = 1UL;
    if (p32 > 0xFFFEUL) { if (err) *err = XMS_ERR_NO_EXT_MEM; return 0; }
    pages = (unsigned int) p32;

    EMB_LOCK();
    for (i = 0; i < g_nh; i++) if (!g_h[i].used) break;
    if (i == g_nh) {
        EMB_UNLOCK();
        if (err) *err = XMS_ERR_NO_HANDLES; return 0;                        /* 0xA1 */
    }
    first = board_alloc(pages);
    if (first == BOARD_NONE) {
        EMB_UNLOCK();
        if (err) *err = XMS_ERR_NO_EXT_MEM; return 0;                        /* 0xA0 */
    }

    g_h[i].used = 1; g_h[i].lock = 0; g_h[i].busy = 0;
    g_h[i].base_kb = 0;                               /* poison: never a linear addr */
    g_h[i].size_kb = (unsigned long) pages * 16UL;    /* rounded-up byte size in KB  */
    g_h[i].on_board = 1; g_h[i].board_page = first;
    EMB_UNLOCK();
    if (handle) *handle = i + 1;
    if (err) *err = 0;
    return 1;
}
#endif

int xms_emb_free(unsigned int handle, unsigned char *err)
{
    emb_handle_t *h;
    EMB_LOCK_DECL;
    EMB_LOCK();
    h = handle_get(handle);
    if (!h)               { EMB_UNLOCK(); if (err) *err = XMS_ERR_INVALID_HANDLE; return 0; }  /* 0xA2 */
    if (h->lock || h->busy) { EMB_UNLOCK(); if (err) *err = XMS_ERR_LOCKED;       return 0; }  /* 0xAB */
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
    if (h->on_board)                                 /* board EMB: return pages, NOT */
        board_free(h->board_page, (unsigned int)(h->size_kb >> 4));  /* a linear extent */
    else
#endif
        extent_free(h->base_kb, h->size_kb);
    h->used = 0; h->lock = 0; h->base_kb = 0; h->size_kb = 0;
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
    h->on_board = 0; h->board_page = 0;
#endif
    EMB_UNLOCK();
    if (err) *err = 0;
    return 1;
}

int xms_emb_lock(unsigned int handle, unsigned long *linear, unsigned char *err)
{
    emb_handle_t *h;
    unsigned long lin_out;
    EMB_LOCK_DECL;
    EMB_LOCK();
    h = handle_get(handle);
    if (!h)              { EMB_UNLOCK(); if (err) *err = XMS_ERR_INVALID_HANDLE; return 0; }  /* 0xA2 */
    if (h->lock == 0xFF) { EMB_UNLOCK(); if (err) *err = XMS_ERR_LOCK_OVERFLOW;  return 0; }  /* 0xAC */

#if !defined(__WATCOMC__) || defined(XMM_CACHE)
    if (h->on_board) {
        unsigned long nb, sz_kb = h->size_kb, bytes = sz_kb * 1024UL;
        unsigned int  bpage = h->board_page;
        unsigned char a20err = 0;
        int           saved_a20 = 0, mrc;
        if (h->busy) { EMB_UNLOCK(); if (err) *err = XMS_ERR_LOCK_FAIL; return 0; }
        nb = extent_alloc(sz_kb);                         /* a fast linear destination */
        if (nb == EMB_NONE) { EMB_UNLOCK(); if (err) *err = XMS_ERR_LOCK_FAIL; return 0; } /* 0xAD */
        h->lock++;                                        /* pin handle across copy so IRQ cannot free/resize it */
        EMB_UNLOCK();
        if (!xms_a20_move_enter(&saved_a20, &a20err)) {
            EMB_LOCK();
            h->lock--;
            extent_free(nb, sz_kb);
            EMB_UNLOCK();
            if (err) *err = a20err ? a20err : XMS_ERR_A20; return 0;             /* 0x82 */
        }
        mrc = board_move_dispatch(bpage, 0UL, nb * 1024UL,
                                  0 /*board->ext*/, 1 /*ext*/, bytes);
        if (!xms_a20_move_leave(saved_a20, &a20err)) {
            EMB_LOCK();
            h->lock--;
            extent_free(nb, sz_kb);
            EMB_UNLOCK();
            if (err) *err = a20err ? a20err : XMS_ERR_A20; return 0;             /* 0x82 */
        }
        EMB_LOCK();
        if (mrc != 0) {
            h->lock--;
            extent_free(nb, sz_kb);
            EMB_UNLOCK();
            if (err) *err = XMS_ERR_LOCK_FAIL; return 0;                         /* 0xAD */
        }
        board_free(bpage, (unsigned int)(sz_kb >> 4));    /* pages back to pool */
        h->on_board = 0; h->board_page = 0; h->base_kb = nb;
        lin_out = h->base_kb * 1024UL;
        EMB_UNLOCK();
        if (linear) *linear = lin_out;
        if (err) *err = 0;
        return 1;
    }

    if (h->lock == 0 && !h->busy && h->size_kb && g_slow_base_kb &&
        h->base_kb >= g_slow_base_kb && MIGRATE_WORTHWHILE(g_board_speed_class)) {
        unsigned long sz_kb = h->size_kb, old_base = h->base_kb;
        unsigned long nb = extent_alloc(sz_kb);
        if (nb != EMB_NONE && nb + sz_kb <= g_slow_base_kb) {
            unsigned char a20err = 0;
            int saved_a20 = 0, rc = -1, a20_ok = 1;
            h->lock++;                                    /* pin handle across copy */
            EMB_UNLOCK();
            if (xms_a20_move_enter(&saved_a20, &a20err)) {
                rc = g_xfer_copy_lin((uint32_t)(nb * 1024UL),
                                     (uint32_t)(old_base * 1024UL),
                                     (uint32_t)(sz_kb * 1024UL));
                if (!xms_a20_move_leave(saved_a20, &a20err)) a20_ok = 0;
            } else {
                a20_ok = 0;
            }
            EMB_LOCK();
            if (!a20_ok) {
                h->lock--;
                extent_free(nb, sz_kb);
                EMB_UNLOCK();
                if (err) *err = a20err ? a20err : XMS_ERR_A20;
                return 0;
            }
            if (rc == 0) { extent_free(old_base, sz_kb); h->base_kb = nb; }
            else         { extent_free(nb, sz_kb); }
            lin_out = h->base_kb * 1024UL;
            EMB_UNLOCK();
            if (linear) *linear = lin_out;
            if (err) *err = 0;
            return 1;
        } else if (nb != EMB_NONE) {
            extent_free(nb, sz_kb);
        }
    }
#endif

    h->lock++;
    lin_out = h->base_kb * 1024UL;
    EMB_UNLOCK();
    if (linear) *linear = lin_out;
    if (err) *err = 0;
    return 1;
}

int xms_emb_unlock(unsigned int handle, unsigned char *err)
{
    emb_handle_t *h;
    EMB_LOCK_DECL;
    EMB_LOCK();
    h = handle_get(handle);
    if (!h)           { EMB_UNLOCK(); if (err) *err = XMS_ERR_INVALID_HANDLE; return 0; }  /* 0xA2 */
    if (h->lock == 0) { EMB_UNLOCK(); if (err) *err = XMS_ERR_NOT_LOCKED;     return 0; }  /* 0xAA */
    h->lock--;
    EMB_UNLOCK();
    if (err) *err = 0;
    return 1;
}

int xms_emb_info(unsigned int handle, unsigned char *lock_count,
                 unsigned int *free_handles, unsigned long *size_kb, unsigned char *err)
{
    emb_handle_t *h;
    unsigned int i, freeh = 0;
    unsigned char lk;
    unsigned long sz;
    EMB_LOCK_DECL;
    EMB_LOCK();
    h = handle_get(handle);
    if (!h) { EMB_UNLOCK(); if (err) *err = XMS_ERR_INVALID_HANDLE; return 0; }  /* 0xA2 */
    for (i = 0; i < g_nh; i++) if (!g_h[i].used) freeh++;
    lk = h->lock;
    sz = h->size_kb;
    EMB_UNLOCK();
    if (lock_count)   *lock_count   = lk;
    if (free_handles) *free_handles = freeh;
    if (size_kb)      *size_kb      = sz;
    if (err) *err = 0;
    return 1;
}

int xms_emb_realloc(unsigned int handle, unsigned long new_kb, unsigned char *err)
{
    emb_handle_t *h;
    EMB_LOCK_DECL;
    EMB_LOCK();
    h = handle_get(handle);
    if (!h)                 { EMB_UNLOCK(); if (err) *err = XMS_ERR_INVALID_HANDLE; return 0; }  /* 0xA2 */
    if (h->lock || h->busy) { EMB_UNLOCK(); if (err) *err = XMS_ERR_LOCKED;         return 0; }  /* 0xAB */
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
    if (h->on_board) {
        unsigned int cur_p = (unsigned int)(h->size_kb >> 4);
        if (new_kb == h->size_kb) { EMB_UNLOCK(); if (err) *err = 0; return 1; }
        if (new_kb == 0UL) {
            board_free(h->board_page, cur_p);
            h->on_board = 0; h->board_page = 0; h->base_kb = 0; h->size_kb = 0;
            EMB_UNLOCK();
            if (err) *err = 0;
            return 1;
        }
        if (new_kb < h->size_kb) {
            unsigned int new_p = (unsigned int)((new_kb + 15UL) >> 4);
            if (new_p == 0) new_p = 1;
            if (new_p < cur_p) board_free((unsigned int)(h->board_page + new_p),
                                          (unsigned int)(cur_p - new_p));
            h->size_kb = (unsigned long) new_p * 16UL;
            EMB_UNLOCK();
            if (err) *err = 0;
            return 1;
        }
        EMB_UNLOCK();
        if (err) *err = XMS_ERR_NO_EXT_MEM;
        return 0;
    }
#endif

    if (new_kb == h->size_kb) { EMB_UNLOCK(); if (err) *err = 0; return 1; }

    if (new_kb < h->size_kb) {                       /* shrink: return the tail */
        if (new_kb == 0) {
            extent_free(h->base_kb, h->size_kb);
            h->base_kb = 0;
        } else {
            extent_free(h->base_kb + new_kb, h->size_kb - new_kb);
        }
        h->size_kb = new_kb;
        EMB_UNLOCK();
        if (err) *err = 0;
        return 1;
    } else {                                          /* grow */
        if (h->size_kb == 0) {                        /* fresh allocation */
            unsigned long base = extent_alloc(new_kb);
            if (base == EMB_NONE) {
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
                if (g_bfreen > 0 && new_kb <= 0xFFFF0UL) {
                    unsigned long p32 = (new_kb + 15UL) >> 4;
                    if (p32 == 0UL) p32 = 1UL;
                    if (p32 <= 0xFFFEUL) {
                        unsigned int first = board_alloc((unsigned int) p32);
                        if (first != BOARD_NONE) {
                            h->on_board = 1; h->board_page = first;
                            h->base_kb = 0; h->size_kb = p32 * 16UL;
                            EMB_UNLOCK();
                            if (err) *err = 0;
                            return 1;
                        }
                    }
                }
#endif
                EMB_UNLOCK();
                if (err) *err = XMS_ERR_NO_EXT_MEM; return 0;
            }
            h->base_kb = base; h->size_kb = new_kb;
            EMB_UNLOCK();
            if (err) *err = 0;
            return 1;
        } else {                                      /* extend in place if possible */
            unsigned long need = new_kb - h->size_kb;
            unsigned long want = h->base_kb + h->size_kb;
            int i, j;
            /* Never grow a fast block across TIER_SPLIT into the slow tier! */
            if (!TIER_SPLIT(want)) {
                for (i = 0; i < g_freen; i++) {
                    if (g_free[i].base_kb == want && g_free[i].size_kb >= need) {
                        g_free[i].base_kb += need;
                        g_free[i].size_kb -= need;
                        if (g_free[i].size_kb == 0) {
                            for (j = i; j < g_freen - 1; j++) g_free[j] = g_free[j + 1];
                            g_freen--;
                        }
                        h->size_kb = new_kb;
                        EMB_UNLOCK();
                        if (err) *err = 0;
                        return 1;
                    }
                }
            }
            EMB_UNLOCK();
            if (err) *err = XMS_ERR_NO_EXT_MEM;       /* no compaction in bring-up */
            return 0;
        }
    }
}

/* Resolve a move endpoint to a 24-bit linear address, validating range.
 * handle 0 => conventional: offset is (segment << 16) | offset. */
static int resolve(unsigned int handle, unsigned long offset, unsigned long length,
                   unsigned long *linear, unsigned char err_handle,
                   unsigned char err_offset, unsigned char *err)
{
    if (handle == 0) {
        unsigned long seg = (offset >> 16) & 0xFFFFUL;
        unsigned long off = offset & 0xFFFFUL;
        unsigned long lin = seg * 16UL + off;
        /* Conventional + HMA real-mode ceiling is 0x10FFF0 (FFFF:FFFF + 1).
         * Reject wraparound / >1 MB+64 KB spills out of handle == 0! */
        if (length > 0x10FFF0UL || lin > 0x10FFF0UL - length) {
            if (err) *err = err_offset;
            return 0;
        }
        *linear = lin;
        return 1;
    } else {
        emb_handle_t *h = handle_get(handle);
        if (!h) { if (err) *err = err_handle; return 0; }
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
        /* fail-loud: a board EMB has no linear address; xms_emb_move must have
         * branched to the windowed path before ever reaching here. */
        if (h->on_board) { if (err) *err = err_handle; return 0; }
#endif
        {
            unsigned long maxb = h->size_kb * 1024UL;
            if (length > maxb || offset > maxb - length) {
                if (err) *err = err_offset;
                return 0;
            }
        }
        *linear = h->base_kb * 1024UL + offset;
        return 1;
    }
}

int xms_emb_move(const xms_move_t *m, unsigned char *err)
{
    unsigned long src_lin, dst_lin;
    emb_handle_t *pin_s = 0, *pin_d = 0;
    if (!m)              { if (err) *err = XMS_ERR_GENERAL; return 0; }
    if (m->length & 1UL) { if (err) *err = XMS_ERR_LENGTH;  return 0; }  /* 0xA7 odd */
    if (m->length == 0)  { if (err) *err = 0; return 1; }                /* no-op */

#if !defined(__WATCOMC__) || defined(XMM_CACHE)   /* Phase 4 windowed Move: host + CACHE target */
    {
        emb_handle_t *hs, *hd;
        int src_board, dst_board;
#if defined(__WATCOMC__)
        unsigned int bflags = emb_irq_save_cli();
#endif
        hs = (m->src_handle != 0) ? handle_get(m->src_handle) : 0;
        hd = (m->dst_handle != 0) ? handle_get(m->dst_handle) : 0;
        src_board = hs && hs->on_board;
        dst_board = hd && hd->on_board;
        if (src_board || dst_board) {
            emb_handle_t *hb, *ho = 0;
            unsigned long boff, other_off, other_lin, maxb;
            unsigned int  other_handle, bpage;
            int           to_board, other_is_ext, mrc;

            if (src_board && dst_board) {
#if defined(__WATCOMC__)
                emb_irq_restore(bflags);
#endif
                if (err) *err = XMS_ERR_GENERAL; return 0;
            }
            if (src_board) { hb = hs; boff = m->src_offset; to_board = 0;
                             other_handle = m->dst_handle; other_off = m->dst_offset; }
            else           { hb = hd; boff = m->dst_offset; to_board = 1;
                             other_handle = m->src_handle; other_off = m->src_offset; }
            maxb = hb->size_kb * 1024UL;
            if (m->length > maxb || boff > maxb - m->length) {
#if defined(__WATCOMC__)
                emb_irq_restore(bflags);
#endif
                if (err) *err = src_board ? XMS_ERR_SRC_OFFSET : XMS_ERR_DST_OFFSET;
                return 0;
            }
            if (other_handle == 0) {
                other_lin = ((other_off >> 16) & 0xFFFFUL) * 16UL + (other_off & 0xFFFFUL);
                if (m->length > 0x10FFF0UL || other_lin > 0x10FFF0UL - m->length) {
#if defined(__WATCOMC__)
                    emb_irq_restore(bflags);
#endif
                    if (err) *err = src_board ? XMS_ERR_DST_OFFSET : XMS_ERR_SRC_OFFSET;
                    return 0;
                }
                other_is_ext = (other_lin >= 0x100000UL || other_lin + m->length > 0x100000UL) ? 1 : 0;
            } else {
                ho = handle_get(other_handle);
                if (!ho) {
#if defined(__WATCOMC__)
                    emb_irq_restore(bflags);
#endif
                    if (err) *err = src_board ? XMS_ERR_DST_HANDLE : XMS_ERR_SRC_HANDLE;
                    return 0;
                }
                maxb = ho->size_kb * 1024UL;
                if (m->length > maxb || other_off > maxb - m->length) {
#if defined(__WATCOMC__)
                    emb_irq_restore(bflags);
#endif
                    if (err) *err = src_board ? XMS_ERR_DST_OFFSET : XMS_ERR_SRC_OFFSET;
                    return 0;
                }
                other_lin = ho->base_kb * 1024UL + other_off;
                other_is_ext = 1;
            }
            if (hb->busy == 0xFFu || (ho && ho->busy == 0xFFu)) {
#if defined(__WATCOMC__)
                emb_irq_restore(bflags);
#endif
                if (err) *err = XMS_ERR_LOCK_OVERFLOW;
                return 0;
            }
            hb->busy++;
            if (ho) ho->busy++;
            bpage = hb->board_page;
#if defined(__WATCOMC__)
            emb_irq_restore(bflags);
#endif
            if (other_is_ext) {
                unsigned char a20err = 0;
                int saved_a20 = 0;
                if (!xms_a20_move_enter(&saved_a20, &a20err)) {
#if defined(__WATCOMC__)
                    bflags = emb_irq_save_cli();
#endif
                    hb->busy--;
                    if (ho) ho->busy--;
#if defined(__WATCOMC__)
                    emb_irq_restore(bflags);
#endif
                    if (err) *err = a20err ? a20err : XMS_ERR_A20;
                    return 0;
                }
                mrc = board_move_dispatch(bpage, boff, other_lin, to_board, 1, m->length);
                if (!xms_a20_move_leave(saved_a20, &a20err)) {
#if defined(__WATCOMC__)
                    bflags = emb_irq_save_cli();
#endif
                    hb->busy--;
                    if (ho) ho->busy--;
#if defined(__WATCOMC__)
                    emb_irq_restore(bflags);
#endif
                    if (err) *err = a20err ? a20err : XMS_ERR_A20;
                    return 0;
                }
            } else {
                mrc = board_move_dispatch(bpage, boff, other_lin, to_board, 0, m->length);
            }
#if defined(__WATCOMC__)
            bflags = emb_irq_save_cli();
#endif
            hb->busy--;
            if (ho) ho->busy--;
#if defined(__WATCOMC__)
            emb_irq_restore(bflags);
#endif
            if (mrc != 0) { if (err) *err = XMS_ERR_GENERAL; return 0; }
            if (err) *err = 0;
            return 1;
        }
#if defined(__WATCOMC__)
        emb_irq_restore(bflags);
#endif
    }
#endif

    {
#if defined(__WATCOMC__)
        unsigned int rflags = emb_irq_save_cli();
#endif
        int ok1 = resolve(m->src_handle, m->src_offset, m->length, &src_lin,
                          XMS_ERR_SRC_HANDLE, XMS_ERR_SRC_OFFSET, err);
        int ok2 = ok1 ? resolve(m->dst_handle, m->dst_offset, m->length, &dst_lin,
                                XMS_ERR_DST_HANDLE, XMS_ERR_DST_OFFSET, err) : 0;
        if (ok2) {
            /* Pin both handles under CLI so an interrupting Free/Realloc/Lock
             * cannot invalidate resolved addresses mid-copy (CR4). */
            pin_s = (m->src_handle != 0) ? handle_get(m->src_handle) : 0;
            pin_d = (m->dst_handle != 0 && m->dst_handle != m->src_handle)
                    ? handle_get(m->dst_handle) : 0;
            if ((pin_s && pin_s->busy == 0xFFu) || (pin_d && pin_d->busy == 0xFFu)) {
                ok2 = 0;
                if (err) *err = XMS_ERR_LOCK_OVERFLOW;
            } else {
                if (pin_s) pin_s->busy++;
                if (pin_d) pin_d->busy++;
            }
        }
#if defined(__WATCOMC__)
        emb_irq_restore(rflags);
#endif
        if (!ok2) return 0;
    }

    if (dst_lin == src_lin) {
#if defined(__WATCOMC__)
        unsigned int uflags = emb_irq_save_cli();
#endif
        if (pin_s) pin_s->busy--;
        if (pin_d) pin_d->busy--;
#if defined(__WATCOMC__)
        emb_irq_restore(uflags);
#endif
        if (err) *err = 0;
        return 1;
    }

    /* The move reads/writes extended memory (>=1 MB), so A20 MUST be on for its
     * duration -- and XMS 3.0 Fn 0Bh preserves the caller's physical A20 state
     * even when both software counters are 0. */
    {
        unsigned char a20err = 0;
        int saved_a20 = 0;
        int rc = 0, a20_ok = 1;
        if (!xms_a20_move_enter(&saved_a20, &a20err)) {
#if defined(__WATCOMC__)
            unsigned int uflags = emb_irq_save_cli();
#endif
            if (pin_s) pin_s->busy--;
            if (pin_d) pin_d->busy--;
#if defined(__WATCOMC__)
            emb_irq_restore(uflags);
#endif
            if (err) *err = a20err ? a20err : XMS_ERR_A20;
            return 0;
        }
        if (dst_lin > src_lin && (dst_lin - src_lin) < m->length) {
            unsigned long delta = dst_lin - src_lin;
            unsigned long rem   = m->length;
            while (rem > 0UL) {
                unsigned long chunk = (rem > delta) ? delta : rem;
                rem -= chunk;
                rc = g_xfer_copy_lin((uint32_t)(dst_lin + rem),
                                     (uint32_t)(src_lin + rem),
                                     (uint32_t) chunk);
                if (rc != 0) break;
            }
        } else {
            rc = g_xfer_copy_lin((uint32_t) dst_lin, (uint32_t) src_lin, (uint32_t) m->length);
        }
        a20_ok = xms_a20_move_leave(saved_a20, &a20err);
#if defined(__WATCOMC__)
        {
            unsigned int uflags = emb_irq_save_cli();
            if (pin_s) pin_s->busy--;
            if (pin_d) pin_d->busy--;
            emb_irq_restore(uflags);
        }
#else
        if (pin_s) pin_s->busy--;
        if (pin_d) pin_d->busy--;
#endif
        if (!a20_ok) { if (err) *err = a20err ? a20err : XMS_ERR_A20; return 0; }
        if (rc != 0) { if (err) *err = XMS_ERR_GENERAL; return 0; }
    }
    if (err) *err = 0;
    return 1;
}
