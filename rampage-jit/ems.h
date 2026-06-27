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
#define EMS_ERR_SUBFUNCTION     0x8Fu  /* undefined subfunction                */

/*============================================================================
 * Version: packed BCD in AL for fn 46h. 3.2 = 0x32. (EMS 4.0 deferred -- see
 * docs/EMS_DESIGN.md s10.)
 *============================================================================*/
#define EMS_VERSION_BCD     0x32u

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
