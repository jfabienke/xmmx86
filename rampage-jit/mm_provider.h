/*============================================================================
 * mm_provider.h - Unified memory-provider interface
 *
 * The composition seam between the memory-manager's UMA action layer and the
 * heterogeneous hardware that can actually supply memory below 1 MB (and the
 * linear extended memory above it). One uniform ops table lets the action
 * layer create UMBs, shadow ROMs, bank-switch pages, mark regions
 * non-cacheable, and query extended memory WITHOUT knowing whether the backing
 * is an EMS expansion card, a motherboard shadow-RAM chipset, statically
 * decoded SRAM, or plain extended RAM.
 *
 * Design: mirrors cache-kit's chipset_ops_t (function pointers + capability
 * flags + UNSUP stubs) so a cache-kit `chipset_ops_t` wraps in via a thin
 * adapter, and rampage-jit board emitters wrap in via another. Return codes
 * are value-compatible with cache-kit HAL_* so delegated results pass through.
 *
 * Targets 16-bit real-mode DOS (Open Watcom C89): int = 16-bit, long = 32-bit.
 * No dynamic allocation; providers are static structs.
 *============================================================================*/

#ifndef MM_PROVIDER_H
#define MM_PROVIDER_H

/*--- result codes (value-compatible with cache-kit HAL_*) ---*/
#define MM_OK          0
#define MM_UNSUP      -1   /* provider does not support this operation */
#define MM_ERR_PARAM  -2
#define MM_ERR_HW     -3

/*--- provider class ---*/
typedef enum {
    MM_PROV_BOARD,     /* bank-switched EMS expansion card (rampage-jit emitter) */
    MM_PROV_CHIPSET,   /* motherboard shadow-RAM chipset (cache-kit chipset_ops_t) */
    MM_PROV_STATIC,    /* memory statically decoded into the UMA (Kiselev / PicoMEM UMB) */
    MM_PROV_EXTENDED   /* linear extended RAM >1 MB (AST ext slice, motherboard) -> XMS */
} mm_class_t;

/*--- capability flags (what this provider can actually do) ---*/
#define MM_CAP_UMB        0x0001u  /* present RW RAM in a UMA block (a UMB)         */
#define MM_CAP_SHADOW     0x0002u  /* shadow a ROM: RAM copy, write-protected       */
#define MM_CAP_BANKSWITCH 0x0004u  /* dynamic map(window,page) remapping            */
#define MM_CAP_BACKFILL   0x0008u  /* fill conventional memory below 640 KB         */
#define MM_CAP_VIDRAM     0x0010u  /* map RAM over A000/B000 (text-mode reclaim)     */
#define MM_CAP_NONCACHE   0x0020u  /* mark a region non-cacheable (bus-master safe)  */
#define MM_CAP_EXTENDED   0x0040u  /* supply linear extended memory for XMS          */
#define MM_CAP_READBACK   0x0080u  /* control registers read back (else keep shadow) */
#define MM_CAP_QUERY      0x0100u  /* detected/configured via a board query API      */

/*--- block mode (value-compatible with cache-kit SHADOW_DISABLED/RO/RW) ---*/
#define MM_MODE_ROM    0   /* original ROM / device visible (RAM disabled)          */
#define MM_MODE_RO     1   /* shadowed: write-protected RAM copy of the ROM         */
#define MM_MODE_RW     2   /* RAM visible read-write -> a usable UMB                */

/*--- a 16 KB-granular region of the address space ---
 * seg = real-mode segment of the first 16 KB block (e.g. 0xD000 = linear 0xD0000);
 * the next block is seg + 0x400. blocks = count of contiguous 16 KB units. */
typedef struct {
    unsigned int  seg;
    unsigned char blocks;
} mm_region_t;

/*============================================================================
 * PROVIDER OPS TABLE
 *
 * Every op returns MM_UNSUP if the provider's class/caps don't cover it (use
 * the mm_stub_* helpers). The action layer checks `caps` first, then calls;
 * the UNSUP fallback keeps a missing op from being a crash.
 *============================================================================*/

typedef struct mm_provider {
    /*--- identity ---*/
    const char   *name;          /* e.g. "AST RAMpage 286", "C&T NEAT", "PicoMEM-EMS" */
    mm_class_t    klass;
    unsigned int  caps;          /* MM_CAP_* bitmask */
    unsigned char page_kb;       /* control granularity in KB (16 for all current HW) */

    /*--- lifecycle ---*/
    int  (*probe)(struct mm_provider *self);     /* 1 = present; resolves base/config  */
    int  (*init)(struct mm_provider *self);      /* one-time arm (e.g. board enable)    */
    void (*done)(struct mm_provider *self);      /* restore prior hardware state        */

    /*--- region enumeration: what this provider serves / can serve ---
     * For STATIC: the blocks it already decodes. For CHIPSET/BOARD: the blocks
     * it CAN map/shadow. idx 0..region_count-1; fills *out and *mode. */
    int  (*region_count)(struct mm_provider *self);
    int  (*region_get)(struct mm_provider *self, int idx, mm_region_t *out, int *mode);

    /*--- UMA block control (UMB + ROM shadow) ---
     * Set a 16 KB region to MM_MODE_RW (UMB), MM_MODE_RO (shadow; caller copies
     * ROM->RAM first), or MM_MODE_ROM (release).
     *   CHIPSET : delegates to chipset_ops_t.shadow_set() per 16 KB block.
     *   BOARD   : RW = map a DRAM page into the window @seg and leave it; RO = UNSUP
     *             (a card can't shadow motherboard ROM it doesn't decode).
     *   STATIC  : RW = verify writable + report (memory is already there); else UNSUP.
     * Internally applies the provider's commit rule (none/enable-once/per-map). */
    int  (*block_set)(struct mm_provider *self, mm_region_t r, int mode);
    int  (*block_get)(struct mm_provider *self, unsigned int seg, int *mode);

    /*--- dynamic bank-switching (BOARD providers only) ---
     * Map physical page `page` into logical window `window`; commit per the
     * board descriptor. Returns MM_UNSUP for non-board providers. */
    int           (*map_page)(struct mm_provider *self, unsigned char window, unsigned int page);
    int           (*unmap_window)(struct mm_provider *self, unsigned char window);
    unsigned char window_count;  /* mappable windows (BOARD); 0 otherwise              */
    unsigned int  max_page;      /* highest valid physical page (BOARD); 0 otherwise   */

    /*--- non-cacheable region (CHIPSET providers; bus-master DMA coherency) ---
     * Mark/clear a region as non-cacheable so a bus master writing it isn't
     * shadowed by a stale CPU cache line. -> chipset_ops_t.nc_write/nc_clear. */
    int  (*nc_set)(struct mm_provider *self, mm_region_t r, int enable);

    /*--- linear extended memory (EXTENDED providers; feeds the XMS layer) ---
     * Report the base (KB, >=1024) and size (KB) of contiguous linear RAM
     * this provider contributes above 1 MB. */
    unsigned long (*ext_base_kb)(struct mm_provider *self);
    unsigned long (*ext_size_kb)(struct mm_provider *self);

    /*--- provider-private backing ---
     * board_descriptor_t* / const chipset_ops_t* / static region table / ext range. */
    void *priv;
} mm_provider_t;

/*============================================================================
 * UNSUP STUBS (assign to ops a provider does not implement)
 *============================================================================*/
int  mm_stub_probe(mm_provider_t *self);
int  mm_stub_init(mm_provider_t *self);
void mm_stub_done(mm_provider_t *self);
int  mm_stub_region_count(mm_provider_t *self);
int  mm_stub_region_get(mm_provider_t *self, int idx, mm_region_t *out, int *mode);
int  mm_stub_block_set(mm_provider_t *self, mm_region_t r, int mode);
int  mm_stub_block_get(mm_provider_t *self, unsigned int seg, int *mode);
int  mm_stub_map_page(mm_provider_t *self, unsigned char window, unsigned int page);
int  mm_stub_unmap_window(mm_provider_t *self, unsigned char window);
int  mm_stub_nc_set(mm_provider_t *self, mm_region_t r, int enable);
unsigned long mm_stub_ext_kb(mm_provider_t *self);

/*============================================================================
 * ADAPTERS - build an mm_provider_t over each backing implementation
 *
 * These live in mm_adapt_*.c and are the ONLY code that knows a provider's
 * native scheme; everything above this line is hardware-agnostic.
 *============================================================================*/

struct board_descriptor;        /* rampage-jit (board_descriptor_t) */
struct chipset_ops;             /* cache-kit  (chipset_ops_t)       */

/* EMS expansion card: map_page -> the JIT emitter; block_set(RW) -> map+leave. */
int mm_from_board(mm_provider_t *out, const struct board_descriptor *bd);

/* Motherboard chipset: block_set -> shadow_set(); nc_set -> nc_write();
 * also wires the chipset's A20 method into the A20 facility below. */
int mm_from_chipset(mm_provider_t *out, const struct chipset_ops *ops);

/* Detect a supported chipset and build a provider over it (MM_UNSUP if none). */
int mm_chipset_autodetect(mm_provider_t *out);

/* Statically decoded UMA SRAM (Kiselev / PicoMEM UMB): probe + verify only. */
int mm_static(mm_provider_t *out, const char *name,
              const mm_region_t *regions, int n_regions);

/* Linear extended RAM (AST ext slice / motherboard) feeding the XMS layer. */
int mm_extended(mm_provider_t *out, const char *name,
                unsigned long base_kb, unsigned long size_kb);

/*============================================================================
 * REGISTRY + ACTION-LAYER DISPATCH HELPERS
 *
 * Probe registers the providers present on this machine; the action layer
 * then works in addresses and lets the registry pick a capable provider.
 *============================================================================*/

#define MM_MAX_PROVIDERS 8

int            mm_register(mm_provider_t *p);          /* after a successful probe()  */
int            mm_provider_count(void);
mm_provider_t *mm_provider_at(int idx);
void           mm_reset(void);                        /* clear the registry (re-init/tests) */

/* First registered provider whose caps include all of `need` AND that can
 * serve `seg` (region_get reports it). NULL if none. */
mm_provider_t *mm_find(unsigned int need, unsigned int seg);

/* Convenience actions: locate a capable provider and perform the op.
 * Return MM_OK / MM_UNSUP (no provider) / hardware error. */
int mm_claim_umb(mm_region_t r);                 /* MM_CAP_UMB    -> block_set RW     */
int mm_shadow_rom(mm_region_t r);                /* MM_CAP_SHADOW -> copy+block_set RO */
int mm_make_noncacheable(mm_region_t r);         /* MM_CAP_NONCACHE -> nc_set         */

/*============================================================================
 * A20 FACILITY (machine concern, not a per-region memory op)
 *
 * A20 gating is a platform property, so it lives beside the providers rather
 * than inside the per-region ops. A chipset (or, later, a machine) adapter
 * registers the active A20 method here; the XMS/HMA layer calls mm_a20_*.
 *============================================================================*/

void        mm_a20_register(int (*get)(void), int (*set)(int), const char *name);
int         mm_a20_get(void);            /* MM_UNSUP if no handler registered */
int         mm_a20_set(int enable);
const char *mm_a20_name(void);

#endif /* MM_PROVIDER_H */
