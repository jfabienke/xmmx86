/*============================================================================
 * xms.h - eXtended Memory Specification (XMS) contract for 80286 machines
 *
 * The public surface of the XMMx86 extended-memory manager: the XMS 3.0
 * function codes, the full error-code set, version/HMA constants, the driver
 * configuration, and the manager-layer C APIs (A20, HMA; EMB/UMB to come).
 *
 * Layering: these managers are pure, host-testable C. The INT 2Fh / far-call
 * entry point (xms_core.c) marshals CPU registers onto these calls; the A20
 * line, HMA, and UMBs reuse the rampage-jit provider seam (mm_provider.h:
 * mm_a20_*, uma_scan/mm_claim_umb) and the extended-memory pool is published
 * through mm_extended() (MM_CAP_EXTENDED).
 *
 * Targets Open Watcom C (16-bit real mode, C89); host-buildable for the
 * conformance harness (see host_test.sh / test_xms.c).
 *============================================================================*/

#ifndef XMS_H
#define XMS_H

/*============================================================================
 * Build tier (#77): the resident image is tailored at INIT to the detected CPU
 * by selecting one of three prebuilt engine blobs. XMM_TIER selects which
 * capability set a given build compiles:
 *   0 = 8086/8088 : UMB-only (no HMA, no extended memory, no movers/super-fns)
 *   1 = 286       : + HMA + extended-memory blocks + LOADALL mover
 *   2 = 386+      : + 32-bit super-functions (88/89/8E/8F) + unreal mover
 * The lower tiers omit the modules they cannot use (xms_emb/xms_hma/ext_mem/
 * gxfer/movers/xms_dispatch32), so the 8086 image is ~7 KB smaller. Default 2
 * (full) keeps existing builds and the host conformance suite unchanged.
 *============================================================================*/
#ifndef XMM_TIER
#define XMM_TIER 2
#endif

/*============================================================================
 * XMS function codes (AH on entry to the XMS control function)
 *============================================================================*/
#define XMS_FN_VERSION          0x00u  /* Get XMS Version Number              */
#define XMS_FN_REQUEST_HMA      0x01u  /* Request High Memory Area            */
#define XMS_FN_RELEASE_HMA      0x02u  /* Release High Memory Area            */
#define XMS_FN_GLOBAL_ENABLE    0x03u  /* Global Enable A20                   */
#define XMS_FN_GLOBAL_DISABLE   0x04u  /* Global Disable A20                  */
#define XMS_FN_LOCAL_ENABLE     0x05u  /* Local Enable A20                    */
#define XMS_FN_LOCAL_DISABLE    0x06u  /* Local Disable A20                   */
#define XMS_FN_QUERY_A20        0x07u  /* Query A20 (physical line state)     */
#define XMS_FN_QUERY_FREE       0x08u  /* Query Free Extended Memory          */
#define XMS_FN_ALLOC            0x09u  /* Allocate Extended Memory Block      */
#define XMS_FN_FREE             0x0Au  /* Free Extended Memory Block          */
#define XMS_FN_MOVE             0x0Bu  /* Move Extended Memory Block          */
#define XMS_FN_LOCK             0x0Cu  /* Lock Extended Memory Block          */
#define XMS_FN_UNLOCK           0x0Du  /* Unlock Extended Memory Block        */
#define XMS_FN_GET_INFO         0x0Eu  /* Get EMB Handle Information           */
#define XMS_FN_REALLOC          0x0Fu  /* Reallocate Extended Memory Block    */
#define XMS_FN_REQUEST_UMB      0x10u  /* Request Upper Memory Block          */
#define XMS_FN_RELEASE_UMB      0x11u  /* Release Upper Memory Block          */
#define XMS_FN_REALLOC_UMB      0x12u  /* Reallocate UMB           (XMS 3.0)  */
/* XMS 3.0 "super" functions: 32-bit sizes for >64 MB (academic on a 286,
 * but probed for by some callers, so advertised). */
#define XMS_FN_QUERY_FREE_ANY   0x88u  /* Query Any Free Extended Memory      */
#define XMS_FN_ALLOC_ANY        0x89u  /* Allocate Any Extended Memory        */
#define XMS_FN_GET_INFO_ANY     0x8Eu  /* Get Extended EMB Handle Information  */
#define XMS_FN_REALLOC_ANY      0x8Fu  /* Reallocate Any Extended Memory      */

/*============================================================================
 * XMS error codes (returned in BL when AX=0)
 *============================================================================*/
#define XMS_ERR_NOT_IMPL          0x80u  /* function not implemented           */
#define XMS_ERR_VDISK             0x81u  /* a VDISK device was detected         */
#define XMS_ERR_A20               0x82u  /* A20 error                           */
#define XMS_ERR_GENERAL           0x8Eu  /* general driver error                */
#define XMS_ERR_FATAL             0x8Fu  /* unrecoverable driver error          */
#define XMS_ERR_HMA_NOT_EXIST     0x90u  /* HMA does not exist                  */
#define XMS_ERR_HMA_IN_USE        0x91u  /* HMA already in use                  */
#define XMS_ERR_HMAMIN            0x92u  /* DX < /HMAMIN parameter              */
#define XMS_ERR_HMA_NOT_ALLOC     0x93u  /* HMA not allocated                   */
#define XMS_ERR_A20_STILL_ENABLED 0x94u  /* A20 still enabled (outstanding refs)*/
#define XMS_ERR_NO_EXT_MEM        0xA0u  /* all extended memory allocated       */
#define XMS_ERR_NO_HANDLES        0xA1u  /* all handles in use                  */
#define XMS_ERR_INVALID_HANDLE    0xA2u  /* invalid handle                      */
#define XMS_ERR_SRC_HANDLE        0xA3u  /* invalid source handle (move)        */
#define XMS_ERR_SRC_OFFSET        0xA4u  /* invalid source offset (move)        */
#define XMS_ERR_DST_HANDLE        0xA5u  /* invalid destination handle (move)   */
#define XMS_ERR_DST_OFFSET        0xA6u  /* invalid destination offset (move)   */
#define XMS_ERR_LENGTH            0xA7u  /* invalid length (move)               */
#define XMS_ERR_OVERLAP           0xA8u  /* invalid overlap (move)              */
#define XMS_ERR_PARITY            0xA9u  /* parity error during move            */
#define XMS_ERR_NOT_LOCKED        0xAAu  /* block is not locked                 */
#define XMS_ERR_LOCKED            0xABu  /* block is locked                     */
#define XMS_ERR_LOCK_OVERFLOW     0xACu  /* lock count overflowed               */
#define XMS_ERR_LOCK_FAIL         0xADu  /* lock failed                         */
#define XMS_ERR_UMB_SMALLER       0xB0u  /* only a smaller UMB is available     */
#define XMS_ERR_NO_UMB            0xB1u  /* no UMBs available                   */
#define XMS_ERR_UMB_SEG           0xB2u  /* invalid UMB segment number          */

/*============================================================================
 * Version + HMA geometry
 *============================================================================*/
#define XMS_VERSION_BCD     0x0300u  /* XMS 3.00, BCD, returned in AX (fn 00h)  */
#define XMS_INTERNAL_REV    0x0301u  /* internal driver revision, returned in BX */

#define XMS_HMA_SEGMENT     0xFFFFu  /* HMA real-mode segment                    */
#define XMS_HMA_OFFSET      0x0010u  /* HMA start offset within that segment     */
#define XMS_HMA_SIZE        0xFFF0u  /* 65520 bytes (FFFF:0010 .. FFFF:FFFF)     */
#define XMS_HMA_REQUEST_ALL 0xFFFFu  /* DX value: TSR/driver wants the whole HMA */

/*============================================================================
 * Driver configuration (parsed from the DEVICE= line: /HMAMIN, /NUMHANDLES)
 *============================================================================*/
#define XMS_DEFAULT_HMAMIN_KB    0u    /* min HMA size an app may request (KB)   */
#define XMS_DEFAULT_NUMHANDLES   32u   /* EMB handle-table size                  */
#define XMS_MAX_HANDLES          128u

/*============================================================================
 * A20 control method (xms_a20_select)
 *============================================================================*/
#define XMS_A20_AUTO     0   /* chipset method if registered, else KBC          */
#define XMS_A20_KBC      1   /* 8042 keyboard controller (port 64h/60h)         */
#define XMS_A20_FAST     2   /* fast A20 / port 92h                             */
#define XMS_A20_CHIPSET  3   /* chipset-direct via the mm_a20 registry (NEAT..) */

/*============================================================================
 * A20 manager (xms_a20.c) - reference-counted, method-abstracted.
 *
 * Local enable/disable (05h/06h) maintain a nesting count; global (03h/04h) a
 * separate flag. The physical line is enabled iff (global || local_count>0).
 * Query (07h) tests the PHYSICAL line (address wrap), never the count.
 * Each manager call returns 1 on success, 0 on failure (and sets *err).
 *============================================================================*/
void         xms_a20_init(void);            /* reset counts + select AUTO method */
int          xms_a20_select(int method);    /* XMS_A20_* ; returns 0 on success  */

int          xms_a20_global_enable(unsigned char *err);   /* fn 03h */
int          xms_a20_global_disable(unsigned char *err);  /* fn 04h */
int          xms_a20_local_enable(unsigned char *err);    /* fn 05h */
int          xms_a20_local_disable(unsigned char *err);   /* fn 06h */
int          xms_a20_query(void);                          /* fn 07h: 1=on 0=off */
/* Internal Move/driver A20 bracket: preserves caller's physical A20 state even
 * when both software counters are 0, and propagates disable failure. */
int          xms_a20_move_enter(int *saved_phys, unsigned char *err);
int          xms_a20_move_leave(int saved_phys, unsigned char *err);

/* introspection (used by the conformance harness) */
unsigned int xms_a20_local_count(void);
int          xms_a20_global_state(void);
void         xms_a20_reset(void);

/*============================================================================
 * HMA manager (xms_hma.c)
 *============================================================================*/
void         xms_hma_init(unsigned int hmamin_kb, int hma_exists);
int          xms_hma_vdisk_present(void);
int          xms_hma_vdisk_info(unsigned long *free_base_kb);
int          xms_hma_request(unsigned int bytes, unsigned char *err);  /* fn 01h */
int          xms_hma_release(unsigned char *err);                      /* fn 02h */
int          xms_hma_exists(void);
int          xms_hma_in_use(void);
unsigned int xms_hma_size(void);

/* Get XMS Version (fn 00h): *ver and *rev BCD, *hma = 1 if the HMA exists. */
void         xms_get_version(unsigned int *ver, unsigned int *rev, int *hma);

/*============================================================================
 * EMB manager (xms_emb.c) - extended memory blocks
 *
 * A handle table over the linear extended pool (KB-granular, first-fit with
 * coalescing). Handles are 1-based; handle 0 in a Move means "conventional
 * memory" and the offset is then a real-mode far pointer (low word = offset,
 * high word = segment). Lock returns the 32-bit linear address, which on a 286
 * (no paging) IS the physical address the NIC/DMA path needs. Each call returns
 * 1 on success, 0 on failure (and sets *err).
 *============================================================================*/

/* Move descriptor (XMS fn 0Bh). For a handle of 0, the matching offset field
 * is a far pointer: (segment << 16) | offset. */
typedef struct {
    unsigned long length;       /* byte count; must be even          */
    unsigned int  src_handle;   /* 0 => conventional (offset=far ptr) */
    unsigned long src_offset;
    unsigned int  dst_handle;   /* 0 => conventional (offset=far ptr) */
    unsigned long dst_offset;
} xms_move_t;

/* base_kb/size_kb describe the pool to manage (typically mm_find_extended()'s
 * range minus any out-of-band DMA reservation); num_handles is /NUMHANDLES. */
int xms_emb_init(unsigned long base_kb, unsigned long size_kb, unsigned int num_handles);

/* RAM-board caching (ISA_BOARD_MEMORY.md §6): register an ISA board as a slower
 * XMS extent above the fast motherboard pool; Alloc/Lock then serve the fast tier
 * first and spill to the board (free, via address-sorted first-fit). On the
 * target this is the registration primitive the caching hook calls (gated
 * XMM_CACHE); the recognize/probe logic stays in a separate, board-conditional
 * blob (never linked into the engine). Also host-test scaffolding. See xms_emb.c. */
#if !defined(__WATCOMC__) || defined(XMM_CACHE)
int xms_emb_add_slow(unsigned long base_kb, unsigned long size_kb);
#endif
#if !defined(__WATCOMC__) || defined(XMM_CACHE)   /* XMS-from-EMS-board (Phase 4): host + CACHE target */
/* Register the detected bank-switched board as a page pool, then allocate board-backed
 * EMBs out of it (reached only via the windowed Move). bd/frame_seg come from the
 * detected board; on host they're test-supplied. */
struct board_descriptor;
void xms_board_pool_init(const struct board_descriptor *bd, unsigned int frame_seg,
                         unsigned int first_page, unsigned int n_pages);
int  xms_emb_alloc_board(unsigned long size_kb, unsigned int *handle, unsigned char *err);
#endif

#if defined(XMM_CACHE)
/* Driven once by xmmeng.asm on the first XMS call (g_xfer up) iff the stub placed
 * a caching blob (cache_seg:cache_off = its relocated base). Wires the mover seam
 * + window into the blob, far-calls its SEED to size the board's slow extent,
 * then registers it via xms_emb_add_slow. pin_pool relays the stub's #73 board-UMA
 * pin (boot header offset 12): nonzero = pool page count, SEED must not re-walk. */
int  cache_drive_seed(unsigned int cache_seg, unsigned int cache_off,
                      unsigned int pin_pool);
#endif

int xms_emb_query_free(unsigned long *largest_kb, unsigned long *total_kb);          /* 08h */
int xms_emb_alloc(unsigned long size_kb, unsigned int *handle, unsigned char *err);  /* 09h */
int xms_emb_free(unsigned int handle, unsigned char *err);                           /* 0Ah */
int xms_emb_move(const xms_move_t *m, unsigned char *err);                           /* 0Bh */
int xms_emb_lock(unsigned int handle, unsigned long *linear, unsigned char *err);    /* 0Ch */
int xms_emb_unlock(unsigned int handle, unsigned char *err);                         /* 0Dh */
int xms_emb_info(unsigned int handle, unsigned char *lock_count,
                 unsigned int *free_handles, unsigned long *size_kb,
                 unsigned char *err);                                                /* 0Eh */
int xms_emb_realloc(unsigned int handle, unsigned long new_size_kb, unsigned char *err); /* 0Fh */
unsigned long xms_emb_highest_addr(void);   /* highest ending pool address, bytes (88h ECX) */

/*============================================================================
 * UMB manager (xms_umb.c) - upper memory blocks
 *
 * A paragraph-granular first-fit allocator (with coalescing) over the upper-
 * memory regions reclaimed from the UMA (uma_scan + mm_claim_umb; see
 * xms_umb_uma.c). Sizes and segments are in paragraphs (16 bytes). Request
 * returns the UMB segment; on 0xB0 the largest available size is returned so
 * the caller can retry.
 *============================================================================*/
typedef struct {
    unsigned int seg;        /* UMB segment (paragraph address) */
    unsigned int size_para;  /* size in 16-byte paragraphs      */
} xms_umb_region_t;

int xms_umb_init(const xms_umb_region_t *regions, int n);            /* seed free list */
int xms_umb_request(unsigned int size_para, unsigned int *seg,
                    unsigned int *actual_para, unsigned char *err);   /* 10h */
int xms_umb_release(unsigned int seg, unsigned char *err);           /* 11h */
int xms_umb_realloc(unsigned int seg, unsigned int new_para, unsigned char *err); /* 12h */
unsigned int xms_umb_max_size(unsigned int seg);                     /* max in-place size (12h err DX) */
unsigned int xms_umb_largest(void);                                  /* largest free (para) */

/* Reclaim empty UMA blocks as UMBs (uma_scan + mm_claim_umb RW) and seed the
 * allocator. Returns total paragraphs made available. (xms_umb_uma.c) */
unsigned int xms_umb_setup_from_uma(const unsigned int *excludes, int n_excludes);

#if !defined(__WATCOMC__)
/* Host-only: backing arrays for the move model (extended pool + a conventional
 * window), so EMB moves are byte-verifiable off-target. */
unsigned char *xms_host_ext(void);
unsigned char *xms_host_conv(void);
#endif

/*============================================================================
 * Dispatcher + driver integration (xms_core.c)
 *
 * xms_dispatch() is the register-marshalling core of the XMS entry point: AH
 * selects the function and results are written back into the register block
 * per the XMS calling convention (AX=1 ok / AX=0 + BL=error; query functions
 * return their value in AX). The resident asm trampoline (Phase 5) copies the
 * real CPU registers in/out around it and hooks INT 2Fh AX=4300h/4310h. Pure C,
 * so the whole calling convention is host-testable.
 *============================================================================*/
typedef struct {
    unsigned int ax, bx, cx, dx, si, di, ds, es;
} xms_regs_t;

/* XMS 3.0 "super" functions (88h/89h/8Eh/8Fh) pass 32-bit sizes/addresses in
 * EAX/EBX/ECX/EDX. The engine entry marshals these into this block and calls
 * xms_dispatch32 ONLY on a 386+ (the asm gate); on a 286/8086 those functions
 * never route here and the 16-bit dispatcher returns BL=80h. The block lives in
 * memory and is manipulated with ordinary (8086) C -- no 386 codegen needed. */
typedef struct {
    unsigned long eax, ebx, ecx, edx;
} xms_regs32_t;

void          xms_dispatch(xms_regs_t *r);
void          xms_dispatch32(xms_regs32_t *r);   /* 386+ super-fns: 88h/89h/8Eh/8Fh */
int           xms_driver_init(unsigned int hmamin_kb, unsigned int num_handles);
unsigned char xms_install_check(void);   /* INT 2Fh AX=4300h -> AL = 0x80 */

#if !defined(__WATCOMC__)
void          xms_test_set_move(const xms_move_t *m);  /* host: stage a Move descriptor */
#endif

#endif /* XMS_H */
