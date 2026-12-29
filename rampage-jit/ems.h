/*============================================================================
 * ems.h - LIM Expanded Memory Specification (EMS 3.2) contract, tier-0 scoped
 *
 * The public surface of the XMMx86 EMS provider: the INT 67h function codes,
 * the EMM status-code set, page geometry, the backend seam, and the manager-
 * layer C API. Scope (see docs/EMS_DESIGN.md): EMS is provided ONLY on the
 * 8088/8086 (tier 0), where a hardware bank-switched RAM board is the sole
 * path to >640 KB and bank-switching is best-in-class. XMS covers 286+.
 *
 * Layering: this handle/page manager is pure, host-testable C bookkeeping. It
 * never touches the bus itself -- a registered backend (ems_map_fn) performs
 * the actual bank-switch (the board JIT on target; a recording mock on host).
 * The INT 67h asm trampoline + the EMMXXXX0 device come in a later increment.
 *
 * ABI note: EMS returns status in AH (0 = success). To mirror that, each
 * manager call RETURNS the EMS status byte directly (EMS_OK or an EMS_ERR_*),
 * writing any results through pointer args -- unlike the XMS managers
 * (1/0 + *err). Pure C89, Open Watcom 16-bit real mode; host-buildable for the
 * conformance harness (see host_test.sh / test_ems.c).
 *============================================================================*/

#ifndef EMS_H
#define EMS_H

/*============================================================================
 * Page geometry + table sizing
 *============================================================================*/
#define EMS_PAGE_SIZE    16384u   /* an EMS page is 16 KB                       */
#define EMS_PAGE_SHIFT   14
#define EMS_PHYS_PAGES   4u       /* windows in the classic 64 KB page frame    */
#define EMS_MAX_HANDLES  64u      /* handle-table size (handle 0 reserved)      */
#define EMS_MAX_PAGES    512u     /* logical-page ceiling (8 MB); board caps it */
#define EMS_NIL          0xFFFFu  /* "no page" sentinel in the page chain       */

/*============================================================================
 * INT 67h function codes (AH on entry)
 *============================================================================*/
#define EMS_FN_STATUS         0x40u  /* Get Manager Status                      */
#define EMS_FN_FRAME_SEG      0x41u  /* Get Page Frame Segment                  */
#define EMS_FN_PAGE_COUNT     0x42u  /* Get Unallocated + Total Page Count      */
#define EMS_FN_ALLOC          0x43u  /* Allocate Pages -> handle                */
#define EMS_FN_MAP            0x44u  /* Map Handle Page (logical -> window)     */
#define EMS_FN_DEALLOC        0x45u  /* Deallocate Pages (free handle)          */
#define EMS_FN_VERSION        0x46u  /* Get EMM Version                         */
#define EMS_FN_SAVE_MAP       0x47u  /* Save Page Map (by handle)               */
#define EMS_FN_RESTORE_MAP    0x48u  /* Restore Page Map (by handle)            */
#define EMS_FN_HANDLE_COUNT   0x4Bu  /* Get Handle Count                        */
#define EMS_FN_HANDLE_PAGES   0x4Cu  /* Get Pages Owned by Handle               */
#define EMS_FN_ALL_PAGES      0x4Du  /* Get Pages for All Handles               */
#define EMS_FN_PAGE_MAP       0x4Eu  /* Get/Set Page Map (AL=00..03)            */

/* EMS 4.0 subset provided on tier-0 (see EMS_DESIGN.md s3a/s10). We report
 * version 4.0 (46h) and implement the detection-safe surface a 4.0-aware client
 * exercises: 58h mappable-physical-array discovery + 50h map-multiple, plus the
 * conveniences 53h/54h (names) and 57h (move/exchange). The map-ANYWHERE 4.0
 * extras (4Fh partial map, 51h realloc, 5Ah raw pages, 55h/56h, 59h, 5Bh-5Dh)
 * remain unimplemented -- a conformant client respects the 4-entry 58h array
 * and behaves like 3.2 over our 4-window frame. */
#define EMS_FN_MAP_MULTI      0x50u  /* Map/Unmap Multiple Handle Pages         */
#define EMS_FN_HANDLE_NAME    0x53u  /* Get/Set Handle Name (AL=00 get/01 set)  */
#define EMS_FN_HANDLE_DIR     0x54u  /* Get Handle Directory (AL=00/01/02)      */
#define EMS_FN_MOVE_REGION    0x57u  /* Move (AL=00) / Exchange (AL=01) Region  */
#define EMS_FN_MAPPABLE       0x58u  /* Get Mappable Physical Address Array     */

/* 4Eh subfunctions (AL) */
#define EMS_SUB_PMAP_GET      0x00u  /* 4Eh: get page map -> ES:DI              */
#define EMS_SUB_PMAP_SET      0x01u  /* 4Eh: set page map <- DS:SI              */
#define EMS_SUB_PMAP_GETSET   0x02u  /* 4Eh: get current then set new           */
#define EMS_SUB_PMAP_SIZE     0x03u  /* 4Eh: get save-array size -> AL          */

/* 50h subfunctions (AL) */
#define EMS_SUB_MAP_BY_PAGE   0x00u  /* 50h: physical operand = window number   */
#define EMS_SUB_MAP_BY_SEG    0x01u  /* 50h: physical operand = window segment  */

/* 53h / 54h subfunctions (AL) */
#define EMS_SUB_NAME_GET      0x00u  /* 53h: get handle name                    */
#define EMS_SUB_NAME_SET      0x01u  /* 53h: set handle name                    */
#define EMS_SUB_DIR_GET_ALL   0x00u  /* 54h: get all handle names               */
#define EMS_SUB_DIR_SEARCH    0x01u  /* 54h: find handle by name                */
#define EMS_SUB_DIR_COUNT     0x02u  /* 54h: get total number of handles        */

/* 57h subfunctions (AL) */
#define EMS_SUB_MOVE          0x00u  /* 57h: move region                        */
#define EMS_SUB_EXCHANGE      0x01u  /* 57h: exchange regions                   */

/* 58h subfunctions (AL) */
#define EMS_SUB_MAPARR_GET    0x00u  /* 58h: get the mappable array -> ES:DI    */
#define EMS_SUB_MAPARR_COUNT  0x01u  /* 58h: get the entry count -> CX          */

#define EMS_PAGE_UNMAP        0xFFFFu /* 50h logical-page sentinel = unmap window */

/* memory-region type byte in the 57h request (offsets 04h / 0Bh) */
#define EMS_MEM_CONVENTIONAL  0x00u
#define EMS_MEM_EXPANDED      0x01u

#define EMS_HANDLE_NAME_LEN   8u      /* handle names are 8 bytes, blank-padded  */

/*============================================================================
 * EMM status codes (returned in AH; 0x00 = success)
 *============================================================================*/
#define EMS_OK                  0x00u  /* success                              */
#define EMS_ERR_INTERNAL        0x80u  /* internal manager error               */
#define EMS_ERR_HARDWARE        0x81u  /* hardware malfunction                 */
#define EMS_ERR_INVALID_HANDLE  0x83u  /* handle does not refer to an alloc     */
#define EMS_ERR_UNDEF_FUNCTION  0x84u  /* function code not supported          */
#define EMS_ERR_NO_HANDLES      0x85u  /* all handles in use                   */
#define EMS_ERR_SAVE_MAP        0x86u  /* error in save/restore of page map    */
#define EMS_ERR_TOTAL_EXCEEDED  0x87u  /* more pages than physically exist     */
#define EMS_ERR_AVAIL_EXCEEDED  0x88u  /* more pages than currently available  */
#define EMS_ERR_ZERO_PAGES      0x89u  /* attempted to allocate zero pages     */
#define EMS_ERR_LOG_RANGE       0x8Au  /* logical page out of range for handle */
#define EMS_ERR_PHYS_RANGE      0x8Bu  /* physical page (window) out of range  */
#define EMS_ERR_SAVE_FULL       0x8Cu  /* page-map save area is full           */
#define EMS_ERR_SAVE_DUP        0x8Du  /* save already done for this handle     */
#define EMS_ERR_RESTORE_NONE    0x8Eu  /* restore with no matching save        */
#define EMS_ERR_SUBFUNCTION     0x8Fu  /* undefined subfunction (AL)           */

/* 57h Move/Exchange status codes (LIM 4.0) */
#define EMS_ERR_MOVE_OVERLAP    0x92u  /* src/dst overlap; move was completed  */
#define EMS_ERR_LEN_EXCEEDS     0x93u  /* length exceeds the region's pages    */
#define EMS_ERR_CONV_EMS_OVL    0x94u  /* conventional & expanded regions overlap */
#define EMS_ERR_OFFSET_RANGE    0x95u  /* offset within logical page >= 16 KB  */
#define EMS_ERR_LEN_TOO_LONG    0x96u  /* region length exceeds 1 MB           */
#define EMS_ERR_EXCH_OVERLAP    0x97u  /* exchange: same-handle regions overlap */
#define EMS_ERR_MEM_TYPE        0x98u  /* source/dest memory type undefined    */

/* 53h / 54h handle-name & 4Eh/57h status codes (LIM 4.0) */
#define EMS_ERR_NAME_NOT_FOUND  0xA0u  /* 54h search: no handle with that name */
#define EMS_ERR_NAME_EXISTS     0xA1u  /* 53h set: that name is already in use */
#define EMS_ERR_WRAP_1MB        0xA2u  /* 57h: conventional region wraps 1 MB  */
#define EMS_ERR_CORRUPT_SRC     0xA3u  /* 4Eh: invalid/corrupt page-map array  */

/*============================================================================
 * Version: packed BCD in AL for fn 46h. 4.0 = 0x40. We report 4.0 and implement
 * the detection-safe 4.0 subset (50h/58h + 53h/54h/57h); see EMS_DESIGN.md s3a.
 *============================================================================*/
#define EMS_VERSION_BCD     0x40u    /* full LIM 4.0 (detection-safe subset)    */
#define EMS_VERSION_32      0x32u    /* lean EMS 3.2 (4.0 fns refused/reclaimed) */

/* Auto API-level threshold (LTEMM-style reclaim): a board with at least this
 * many 16 KB pages (>= 1 MB) gets the full 4.0 surface -- the move/map-multiple/
 * name machinery is worth its ~2.4 KB on a board big enough for 4.0-era,
 * multitasker-style use. A smaller board gets lean 3.2 and that code is
 * reclaimed at INIT. One tunable knob; see ems_detect_level() + EMS_DESIGN.md. */
#define EMS_AUTO_40_MIN_PAGES  64u   /* 64 * 16 KB = 1 MB */

/* Runtime API level (0x40 full / 0x32 lean), set once at INIT from board
 * capacity by ems_detect_level(); read by the dispatcher (version + 4.0 gate). */
extern unsigned char g_ems_level;

/* Client-mappable frame windows: EMS_PHYS_PAGES normally; 3 when the /EMSHIGH
 * one-page pin parked the driver in window 3 (ems_uma_pin drops it at INIT --
 * the manager never maps/restores/reports the pinned window again). */
extern unsigned char g_ems_win_avail;

/*============================================================================
 * Backend seam
 *
 * The manager decides WHICH board page belongs in WHICH window; the backend
 * makes it so (a page-register write on the board -- the board JIT on target).
 * Registered at init; host tests install a recording mock. The backend returns
 * EMS_OK or an EMS_ERR_* (e.g. EMS_ERR_HARDWARE).
 *
 * total_pages is the board's 16 KB page count (caps allocation, <= EMS_MAX_PAGES)
 * and frame_seg is the real-mode segment of physical window 0.
 *============================================================================*/
typedef unsigned char (*ems_map_fn)(unsigned int board_page, unsigned char window);

void ems_backend_set(ems_map_fn map, unsigned int total_pages, unsigned int frame_seg);

/*============================================================================
 * Handle/page manager (ems_core.c)
 *
 * Handles are 1-based (handle 0 reserved). A handle owns `count` logical pages
 * numbered 0..count-1; each is backed by some board page, chained in order so
 * Map(handle, logical) resolves to a board page. Allocation is first-free over
 * the board page pool (no contiguity required by EMS).
 *============================================================================*/
void          ems_init(void);                                     /* reset tables */

unsigned char ems_status(void);                                   /* fn 40h */
unsigned int  ems_frame_segment(void);                            /* fn 41h */
unsigned char ems_page_count(unsigned int *total, unsigned int *avail);     /* fn 42h */
unsigned char ems_alloc(unsigned int pages, unsigned int *handle);          /* fn 43h */
unsigned char ems_map_page(unsigned int handle, unsigned int logical,
                           unsigned char window);                 /* fn 44h */
unsigned char ems_dealloc(unsigned int handle);                   /* fn 45h */
unsigned char ems_version(unsigned char *bcd);                    /* fn 46h */
unsigned char ems_save_map(unsigned int handle);                  /* fn 47h */
unsigned char ems_restore_map(unsigned int handle);              /* fn 48h */
unsigned char ems_handle_count(unsigned int *count);              /* fn 4Bh */
unsigned char ems_handle_pages(unsigned int handle, unsigned int *pages);   /* fn 4Ch */

/* fn 4Dh: fill caller arrays (handle ids + page counts), up to `max` entries;
 * *n receives the number of active handles written. */
unsigned char ems_all_handle_pages(unsigned int *handles, unsigned int *pages,
                                   unsigned int max, unsigned int *n);

/* Introspection for the conformance harness: which board page is currently in
 * `window` (EMS_NIL if unmapped). */
unsigned int  ems_window_board_page(unsigned char window);

/*============================================================================
 * EMS 4.0 conveniences (handle names + move/exchange) -- tier-0 opportunistic
 *============================================================================*/

/* 53h get/set handle name. Names are EMS_HANDLE_NAME_LEN bytes (not NUL-term).
 * An all-zero name un-names the handle. Set rejects a duplicate non-empty name
 * (EMS_ERR_NAME_EXISTS). Both take NEAR buffers; the INT 67h trampoline copies
 * the client's ES:DI / DS:SI buffer to/from a near buffer (wiring increment). */
unsigned char ems_get_name(unsigned int handle, char *name8);          /* 53h/00 */
unsigned char ems_set_name(unsigned int handle, const char *name8);    /* 53h/01 */

/* 54h get handle directory. */
unsigned char ems_handle_dir(unsigned int *handles, char *names,
                             unsigned int max, unsigned int *n);        /* 54h/00 */
unsigned char ems_find_name(const char *name8, unsigned int *handle);   /* 54h/01 */
unsigned char ems_total_handles(unsigned int *total);                   /* 54h/02 */

/* Physical (window) map snapshot/restore -- used internally by 57h to preserve
 * the caller's mapping while it borrows windows; also the core of 4Eh. */
void          ems_phys_snapshot(unsigned int out_pages[EMS_PHYS_PAGES]);
unsigned char ems_phys_restore(const unsigned int pages[EMS_PHYS_PAGES]);
/* Pin/unpin an EMS handle across interruptible fn 57h Move chunks (N3). */
unsigned char ems_handle_pin(unsigned int handle);
void          ems_handle_unpin(unsigned int handle);

/* 58h: number of mappable physical pages (the page-frame windows). The array of
 * {segment, page#} entries is built from ems_frame_segment() in the dispatcher. */
unsigned char ems_mappable_count(unsigned int *count);

/* 50h: map (or unmap, logical==EMS_PAGE_UNMAP) `count` pages of `handle`. pairs
 * is a flat [logical, physical] array; physical is a window number (by_segment=0)
 * or a window segment (by_segment=1). */
unsigned char ems_map_multi(unsigned int handle, unsigned int count,
                            const unsigned int *pairs, int by_segment);

/* 57h Move/Exchange request (parsed from the 18-byte wire struct, RBIL #03653).
 * For EMS, (page,offset) = logical page + offset within it; for conventional,
 * (page=segment, offset) form a real-mode seg:off address. */
typedef struct {
    unsigned long length;        /* bytes to move/exchange                     */
    unsigned char src_type;      /* EMS_MEM_CONVENTIONAL / EMS_MEM_EXPANDED    */
    unsigned int  src_handle;    /* EMS handle (0 if conventional)             */
    unsigned int  src_offset;    /* offset in page (EMS) / segment offset (conv)*/
    unsigned int  src_page_seg;  /* logical page (EMS) / segment (conv)        */
    unsigned char dst_type;
    unsigned int  dst_handle;
    unsigned int  dst_offset;
    unsigned int  dst_page_seg;
} ems_move_t;

/* 57h: move (exchange=0) or exchange (exchange=1) per the parsed request. */
unsigned char ems_move(const ems_move_t *m, int exchange);

/* Conventional-memory byte access seam (ems_conv.c): target uses far pointers;
 * the host build simulates conventional space + the page-frame windows so the
 * mover is data-integrity testable. */
void ems_conv_read (unsigned int seg, unsigned int off, void *dst, unsigned int n);
void ems_conv_write(unsigned int seg, unsigned int off, const void *src, unsigned int n);

#if !defined(__WATCOMC__)
void ems_conv_host_reset(void);   /* clear the host conventional + board sim */
#endif

/*============================================================================
 * INT 67h dispatcher (ems_core.c)
 *
 * ems_dispatch() is the register-marshalling core of the EMS entry point: AH
 * selects the function and results are written back into the register block per
 * the INT 67h calling convention (status in AH; per-fn outputs in AL/BX/DX).
 * The resident asm trampoline (ems67.asm) copies the real CPU registers in/out
 * around it and owns INT 67h. Pure C, so the whole convention is host-testable.
 *============================================================================*/
typedef struct {
    unsigned int ax, bx, cx, dx, si, di, ds, es;
} ems_regs_t;

void ems_dispatch(ems_regs_t *r);

#endif /* EMS_H */
