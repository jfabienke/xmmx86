/*============================================================================
 * ems_core.c - LIM EMS 3.2 handle/page manager (tier-0 / 8088)
 *
 * Pure C89 bookkeeping over a board's pool of 16 KB pages: handle allocation,
 * logical->board page chaining, the four-window map state, and page-map
 * save/restore. The actual bank-switch is delegated to a registered backend
 * (ems_map_fn) -- the board JIT on target, a recording mock on the host -- so
 * this file is fully host-testable (see test_ems.c). See docs/EMS_DESIGN.md.
 *============================================================================*/

#include "ems.h"

/* All EMS metadata/map mutations bracket under CLI on target so even if
 * reached from fn 57h (IF=1), hardware OUT + g_window[] stay atomic (HR2). */
#if defined(__WATCOMC__)
static unsigned int ems_irq_save_cli(void);
#pragma aux ems_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void ems_irq_restore(unsigned int f);
#pragma aux ems_irq_restore = "push ax" "popf" parm [ax];
#define EMS_LOCK(f)   unsigned int f = ems_irq_save_cli()
#define EMS_UNLOCK(f) ems_irq_restore(f)
#else
#define EMS_LOCK(f)   do { (void)0; } while (0)
#define EMS_UNLOCK(f) do { (void)0; } while (0)
#endif

/*--- registered backend ----------------------------------------------------*/
static ems_map_fn   g_backend;       /* performs the hardware page map        */
static unsigned int g_total_pages;   /* board's 16 KB page count (<= MAX_PAGES)*/
static unsigned int g_frame_seg;     /* real-mode segment of window 0          */

/*--- board page pool -------------------------------------------------------*/
static unsigned char g_owner[EMS_MAX_PAGES];  /* 0 = free, else owning handle  */
static unsigned int  g_link[EMS_MAX_PAGES];   /* next board page in chain / NIL */
static unsigned int  g_free;                  /* free board pages              */

/*--- handle table (handle 0 reserved) --------------------------------------*/
static struct {
    unsigned char used;
    unsigned char busy;    /* active fn 57h Move pin count (N3 IRQ safety)   */
    unsigned int  count;   /* logical pages owned                            */
    unsigned int  first;   /* head of the board-page chain / NIL             */
    unsigned char saved;   /* a page-map snapshot is held                    */
    unsigned int  save[EMS_PHYS_PAGES];  /* snapshot of the window map        */
    char          name[EMS_HANDLE_NAME_LEN]; /* 4.0 handle name (blank=unnamed)*/
} g_handle[EMS_MAX_HANDLES];

/*--- current window map ----------------------------------------------------*/
static unsigned int g_window[EMS_PHYS_PAGES]; /* board page in each window/NIL */

/*--- runtime EMS API level (LTEMM-style): 0x40 = full 4.0, 0x32 = lean 3.2.
 * Set once at INIT by ems_detect_level() from the detected board's capacity;
 * in INITIALISED data so it survives the lazy BSS-zero (like g_ems_inited).
 * In lean mode the six 4.0 functions are refused (84h) and their handler code
 * (the CODE40 class) is reclaimed by the stub -- the resident analogue of
 * LTEMM setting its device break address to func16 vs emminit. ------------*/
unsigned char g_ems_level = EMS_VERSION_BCD;

/*--- client-mappable window count (/EMSHIGH one-page pin): normally all four
 * frame windows; when the INIT pin parks the driver in window 3, the manager
 * must NEVER touch it again -- not map, not restore, not report (WINDOW LAW:
 * the driver executes from behind that register). ems_uma_pin (provider,
 * CODEINIT) drops this to 3 at INIT. In INITIALISED data (nonzero) so it
 * survives both the blob copy and the lazy BSS-zero. ----------------------*/
unsigned char g_ems_win_avail = EMS_PHYS_PAGES;

/* the six functions beyond EMS 3.2 -- gated off (and code-reclaimed) in lean mode */
static int ems_is_40_fn(unsigned char fn)
{
    return fn == EMS_FN_PAGE_MAP  || fn == EMS_FN_MAP_MULTI ||
           fn == EMS_FN_HANDLE_NAME || fn == EMS_FN_HANDLE_DIR ||
           fn == EMS_FN_MOVE_REGION || fn == EMS_FN_MAPPABLE;
}

/*============================================================================
 * backend registration
 *============================================================================*/
void ems_backend_set(ems_map_fn map, unsigned int total_pages, unsigned int frame_seg)
{
    g_backend     = map;
    g_total_pages = (total_pages > EMS_MAX_PAGES) ? EMS_MAX_PAGES : total_pages;
    g_frame_seg   = frame_seg;
}

/*============================================================================
 * reset all allocation state (call after ems_backend_set)
 *============================================================================*/
/*--- clear a handle's 8-byte name (all zero = unnamed) ---------------------*/
static void clear_name(unsigned int h)
{
    unsigned int k;
    for (k = 0; k < EMS_HANDLE_NAME_LEN; k++)
        g_handle[h].name[k] = 0;
}

void ems_init(void)
{
    unsigned int i;

    for (i = 0; i < EMS_MAX_PAGES; i++) {
        g_owner[i] = 0;
        g_link[i]  = EMS_NIL;
    }
    for (i = 0; i < EMS_MAX_HANDLES; i++) {
        g_handle[i].used  = 0;
        g_handle[i].busy  = 0;
        g_handle[i].count = 0;
        g_handle[i].first = EMS_NIL;
        g_handle[i].saved = 0;
        clear_name(i);
    }
    for (i = 0; i < EMS_PHYS_PAGES; i++)
        g_window[i] = EMS_NIL;

    g_free = g_total_pages;
}

/*--- walk a handle's chain to its n-th logical page ------------------------*/
static unsigned int nth_board_page(unsigned int first, unsigned int n)
{
    unsigned int p = first;
    while (n-- > 0 && p != EMS_NIL)
        p = g_link[p];
    return p;
}

static int handle_ok(unsigned int h)
{
    return (h != 0 && h < EMS_MAX_HANDLES && g_handle[h].used);
}

/*============================================================================
 * fn 40h - Get Manager Status
 *============================================================================*/
unsigned char ems_status(void)
{
    return (g_backend != 0) ? EMS_OK : EMS_ERR_HARDWARE;
}

/*============================================================================
 * fn 41h - Get Page Frame Segment
 *============================================================================*/
unsigned int ems_frame_segment(void)
{
    return g_frame_seg;
}

/*============================================================================
 * fn 42h - Get Unallocated + Total Page Count
 *============================================================================*/
unsigned char ems_page_count(unsigned int *total, unsigned int *avail)
{
    if (total) *total = g_total_pages;
    if (avail) *avail = g_free;
    return EMS_OK;
}

/*============================================================================
 * fn 43h - Allocate Pages -> handle
 *============================================================================*/
unsigned char ems_alloc(unsigned int pages, unsigned int *handle)
{
    unsigned int h, got, p, prev;
    EMS_LOCK(flags);

    if (pages == 0)            { EMS_UNLOCK(flags); return EMS_ERR_ZERO_PAGES; }
    if (pages > g_total_pages) { EMS_UNLOCK(flags); return EMS_ERR_TOTAL_EXCEEDED; }
    if (pages > g_free)        { EMS_UNLOCK(flags); return EMS_ERR_AVAIL_EXCEEDED; }

    for (h = 1; h < EMS_MAX_HANDLES; h++)
        if (!g_handle[h].used) break;
    if (h >= EMS_MAX_HANDLES)  { EMS_UNLOCK(flags); return EMS_ERR_NO_HANDLES; }

    /* claim `pages` free board pages, chained in allocation order */
    prev = EMS_NIL;
    got  = 0;
    for (p = 0; p < g_total_pages && got < pages; p++) {
        if (g_owner[p] != 0) continue;
        g_owner[p] = (unsigned char) h;
        g_link[p]  = EMS_NIL;
        if (prev == EMS_NIL) g_handle[h].first = p;
        else                 g_link[prev] = p;
        prev = p;
        got++;
    }

    g_handle[h].used  = 1;
    g_handle[h].busy  = 0;
    g_handle[h].count = pages;
    g_handle[h].saved = 0;
    clear_name(h);
    g_free -= pages;
    EMS_UNLOCK(flags);

    if (handle) *handle = h;
    return EMS_OK;
}

static unsigned char window_set(unsigned int board, unsigned char window)
{
    unsigned char rc = EMS_OK;
    EMS_LOCK(flags);
    if (g_backend != 0)
        rc = g_backend(board, window);     /* EMS_NIL => backend unmaps */
    if (rc == EMS_OK)
        g_window[window] = board;
    EMS_UNLOCK(flags);
    return rc;
}

/*============================================================================
 * fn 44h - Map/Unmap Handle Page (logical page of handle -> physical window).
 * Per LIM EMS 4.0, BX=0FFFFh (EMS_PAGE_UNMAP) unmaps the physical window when
 * running in 4.0 mode; in lean 3.2 mode 0FFFFh remains an out-of-range page.
 *============================================================================*/
unsigned char ems_map_page(unsigned int handle, unsigned int logical, unsigned char window)
{
    unsigned int board;
    unsigned char rc;
    EMS_LOCK(flags);

    if (!handle_ok(handle))            { EMS_UNLOCK(flags); return EMS_ERR_INVALID_HANDLE; }
    if (window >= g_ems_win_avail)     { EMS_UNLOCK(flags); return EMS_ERR_PHYS_RANGE; }
    if (g_backend == 0)                { EMS_UNLOCK(flags); return EMS_ERR_HARDWARE; }
    if (logical == EMS_PAGE_UNMAP && g_ems_level >= EMS_VERSION_BCD) {
        rc = window_set(EMS_NIL, window);
        EMS_UNLOCK(flags);
        return rc;
    }
    if (logical >= g_handle[handle].count) { EMS_UNLOCK(flags); return EMS_ERR_LOG_RANGE; }

    board = nth_board_page(g_handle[handle].first, logical);
    if (board == EMS_NIL)              { EMS_UNLOCK(flags); return EMS_ERR_INTERNAL; }

    rc = window_set(board, window);
    EMS_UNLOCK(flags);
    return rc;
}

/*============================================================================
 * fn 45h - Deallocate Pages (free a handle)
 *============================================================================*/
unsigned char ems_dealloc(unsigned int handle)
{
    unsigned int p, next, w;
    unsigned char rc;
    EMS_LOCK(flags);

    if (!handle_ok(handle))     { EMS_UNLOCK(flags); return EMS_ERR_INVALID_HANDLE; }
    if (g_handle[handle].busy)  { EMS_UNLOCK(flags); return EMS_ERR_INTERNAL; }     /* N3: pinned by active 57h Move */
    if (g_handle[handle].saved) { EMS_UNLOCK(flags); return EMS_ERR_SAVE_MAP; }      /* LIM 3.2/4.0: 0x86 */

    /* Unmap any physical window currently pointing at a page owned by this handle
     * so freed pages never stay physically mapped and alias future allocations.
     * Abort without freeing pages if a hardware unmap fails! */
    for (w = 0; w < g_ems_win_avail; w++) {
        if (g_window[w] != EMS_NIL && g_window[w] < g_total_pages &&
            g_owner[g_window[w]] == (unsigned char) handle) {
            rc = window_set(EMS_NIL, (unsigned char) w);
            if (rc != EMS_OK) { EMS_UNLOCK(flags); return rc; }
        }
    }

    p = g_handle[handle].first;
    while (p != EMS_NIL) {
        next = g_link[p];
        g_owner[p] = 0;
        g_link[p]  = EMS_NIL;
        g_free++;
        p = next;
    }
    g_handle[handle].used  = 0;
    g_handle[handle].count = 0;
    g_handle[handle].first = EMS_NIL;
    g_handle[handle].saved = 0;
    clear_name(handle);
    EMS_UNLOCK(flags);
    return EMS_OK;
}

/*============================================================================
 * fn 46h - Get EMM Version (packed BCD)
 *============================================================================*/
unsigned char ems_version(unsigned char *bcd)
{
    if (bcd) *bcd = g_ems_level;          /* 0x40 full / 0x32 lean (set at INIT) */
    return EMS_OK;
}

/*============================================================================
 * fn 47h - Save Page Map (snapshot the window map for this handle)
 *============================================================================*/
unsigned char ems_save_map(unsigned int handle)
{
    unsigned int w;

    if (!handle_ok(handle))     return EMS_ERR_INVALID_HANDLE;
    if (g_handle[handle].saved) return EMS_ERR_SAVE_DUP;

    for (w = 0; w < EMS_PHYS_PAGES; w++)
        g_handle[handle].save[w] = g_window[w];
    g_handle[handle].saved = 1;
    return EMS_OK;
}

/*============================================================================
 * fn 48h - Restore Page Map (re-establish a saved window map)
 *============================================================================*/
unsigned char ems_restore_map(unsigned int handle)
{
    unsigned int w;
    unsigned char rc;

    if (!handle_ok(handle))      return EMS_ERR_INVALID_HANDLE;
    if (!g_handle[handle].saved) return EMS_ERR_RESTORE_NONE;

    for (w = 0; w < g_ems_win_avail; w++) {   /* never touch a pinned window */
        rc = window_set(g_handle[handle].save[w], (unsigned char) w);  /* EMS_NIL => unmap */
        if (rc != EMS_OK) return rc;
    }
    g_handle[handle].saved = 0;
    return EMS_OK;
}

/*============================================================================
 * fn 4Bh - Get Handle Count (active handles)
 *============================================================================*/
unsigned char ems_handle_count(unsigned int *count)
{
    unsigned int h, n = 0;
    for (h = 1; h < EMS_MAX_HANDLES; h++)
        if (g_handle[h].used) n++;
    if (count) *count = n;
    return EMS_OK;
}

/*============================================================================
 * fn 4Ch - Get Pages Owned by Handle
 *============================================================================*/
unsigned char ems_handle_pages(unsigned int handle, unsigned int *pages)
{
    if (!handle_ok(handle)) return EMS_ERR_INVALID_HANDLE;
    if (pages) *pages = g_handle[handle].count;
    return EMS_OK;
}

/*============================================================================
 * fn 4Dh - Get Pages for All Handles
 *============================================================================*/
unsigned char ems_all_handle_pages(unsigned int *handles, unsigned int *pages,
                                   unsigned int max, unsigned int *n)
{
    unsigned int h, w = 0;
    for (h = 1; h < EMS_MAX_HANDLES; h++) {
        if (!g_handle[h].used) continue;
        if (w < max) {
            if (handles) handles[w] = h;
            if (pages)   pages[w]   = g_handle[h].count;
        }
        w++;
    }
    if (n) *n = w;
    return EMS_OK;
}

/*============================================================================
 * introspection (harness): board page currently in `window`
 *============================================================================*/
unsigned int ems_window_board_page(unsigned char window)
{
    return (window < EMS_PHYS_PAGES) ? g_window[window] : EMS_NIL;
}

/*============================================================================
 * 4.0-ONLY helpers (53h/54h names, 4Eh/57h snapshot, 58h/50h map-anywhere).
 * Placed in the CODE40 class so the stub can reclaim them at INIT when the
 * detected board makes lean 3.2 the right level (LTEMM's reclaim trick). NONE
 * of these may be called from a 3.2 path -- the dispatcher gates the six 4.0
 * functions off in lean mode, so these are unreachable once reclaimed.
 * (ems_conv stays resident: 4Dh, a 3.2 fn, reaches it via get_word/put_word.)
 *============================================================================*/
#ifdef __WATCOMC__
#pragma code_seg ( "EMS40_TEXT", "CODE40" )
#endif

/*============================================================================
 * 4.0 handle names (fn 53h / 54h)
 *============================================================================*/
static int name_is_blank(const char *n)
{
    unsigned int k;
    for (k = 0; k < EMS_HANDLE_NAME_LEN; k++)
        if (n[k] != 0) return 0;
    return 1;
}

static int name_eq(const char *a, const char *b)
{
    unsigned int k;
    for (k = 0; k < EMS_HANDLE_NAME_LEN; k++)
        if (a[k] != b[k]) return 0;
    return 1;
}

/* fn 53h/00 - get a handle's name into name8 (EMS_HANDLE_NAME_LEN bytes) */
unsigned char ems_get_name(unsigned int handle, char *name8)
{
    unsigned int k;
    if (!handle_ok(handle)) return EMS_ERR_INVALID_HANDLE;
    for (k = 0; k < EMS_HANDLE_NAME_LEN; k++)
        name8[k] = g_handle[handle].name[k];
    return EMS_OK;
}

/* fn 53h/01 - set a handle's name; a non-blank name must be unique */
unsigned char ems_set_name(unsigned int handle, const char *name8)
{
    unsigned int h, k;

    if (!handle_ok(handle)) return EMS_ERR_INVALID_HANDLE;

    if (!name_is_blank(name8)) {
        for (h = 1; h < EMS_MAX_HANDLES; h++)
            if (h != handle && g_handle[h].used && name_eq(g_handle[h].name, name8))
                return EMS_ERR_NAME_EXISTS;
    }
    for (k = 0; k < EMS_HANDLE_NAME_LEN; k++)
        g_handle[handle].name[k] = name8[k];
    return EMS_OK;
}

/* fn 54h/00 - fill caller arrays with {handle, name} for each active handle;
 * names is a flat array of `max` * EMS_HANDLE_NAME_LEN bytes. */
unsigned char ems_handle_dir(unsigned int *handles, char *names,
                             unsigned int max, unsigned int *n)
{
    unsigned int h, k, w = 0;
    for (h = 1; h < EMS_MAX_HANDLES; h++) {
        if (!g_handle[h].used) continue;
        if (w < max) {
            if (handles) handles[w] = h;
            if (names)
                for (k = 0; k < EMS_HANDLE_NAME_LEN; k++)
                    names[w * EMS_HANDLE_NAME_LEN + k] = g_handle[h].name[k];
        }
        w++;
    }
    if (n) *n = w;
    return EMS_OK;
}

/* fn 54h/01 - find the handle owning a (non-blank) name */
unsigned char ems_find_name(const char *name8, unsigned int *handle)
{
    unsigned int h;
    if (name_is_blank(name8)) return EMS_ERR_NAME_NOT_FOUND;
    for (h = 1; h < EMS_MAX_HANDLES; h++)
        if (g_handle[h].used && name_eq(g_handle[h].name, name8)) {
            if (handle) *handle = h;
            return EMS_OK;
        }
    return EMS_ERR_NAME_NOT_FOUND;
}

/* fn 54h/02 - total number of handles the manager supports (0 reserved) */
unsigned char ems_total_handles(unsigned int *total)
{
    if (total) *total = EMS_MAX_HANDLES - 1u;
    return EMS_OK;
}

/*============================================================================
 * physical window-map snapshot / restore (internal; used by 57h, core of 4Eh)
 *============================================================================*/
void ems_phys_snapshot(unsigned int out_pages[EMS_PHYS_PAGES])
{
    unsigned int w;
    for (w = 0; w < EMS_PHYS_PAGES; w++)
        out_pages[w] = g_window[w];
}

unsigned char ems_phys_restore(const unsigned int pages[EMS_PHYS_PAGES])
{
    unsigned int w;
    unsigned char rc;
    /* Pre-validate ALL entries before mutating any hardware window: rejects
     * out-of-range page numbers AND prevents callers from mapping /EMSHIGH's
     * pinned residency page (>= g_total_pages) via INT 67h AH=4Eh! */
    for (w = 0; w < g_ems_win_avail; w++) {
        if (pages[w] != EMS_NIL && pages[w] >= g_total_pages)
            return EMS_ERR_CORRUPT_SRC;
    }
    for (w = 0; w < g_ems_win_avail; w++) {   /* never touch a pinned window */
        rc = window_set(pages[w], (unsigned char) w);   /* EMS_NIL => unmap */
        if (rc != EMS_OK) return rc;
    }
    return EMS_OK;
}

unsigned char ems_handle_pin(unsigned int handle)
{
    EMS_LOCK(flags);
    if (!handle_ok(handle)) { EMS_UNLOCK(flags); return EMS_ERR_INVALID_HANDLE; }
    if (g_handle[handle].busy == 0xFFu) { EMS_UNLOCK(flags); return EMS_ERR_INTERNAL; }
    g_handle[handle].busy++;
    EMS_UNLOCK(flags);
    return EMS_OK;
}

void ems_handle_unpin(unsigned int handle)
{
    EMS_LOCK(flags);
    if (handle_ok(handle) && g_handle[handle].busy > 0u)
        g_handle[handle].busy--;
    EMS_UNLOCK(flags);
}

/*============================================================================
 * 4.0 map-anywhere subset (58h mappable array + 50h map-multiple)
 *============================================================================*/

/* fn 58h - number of mappable physical pages: the frame windows the manager may
 * hand to clients (3 when /EMSHIGH pinned the driver into window 3, else 4). */
unsigned char ems_mappable_count(unsigned int *count)
{
    if (count) *count = g_ems_win_avail;
    return EMS_OK;
}

/* fn 50h - map/unmap several pages of one handle in a single call. Each pair is
 * [logical, physical]; physical is a window number (by_segment=0) or a window
 * segment (by_segment=1). logical==EMS_PAGE_UNMAP unmaps that window. */
unsigned char ems_map_multi(unsigned int handle, unsigned int count,
                            const unsigned int *pairs, int by_segment)
{
    unsigned int  i, frame = g_frame_seg;

    if (!handle_ok(handle))      return EMS_ERR_INVALID_HANDLE;
    if (count == 0)              return EMS_OK;
    if (count > EMS_PHYS_PAGES)  return EMS_ERR_PHYS_RANGE;   /* only 4 windows */

    for (i = 0; i < count; i++) {
        unsigned int logical = pairs[2 * i];
        unsigned int phys    = pairs[2 * i + 1];
        unsigned int window;
        unsigned char rc;

        if (by_segment) {
            if (phys < frame || ((phys - frame) & 0x03FFu) != 0)
                return EMS_ERR_PHYS_RANGE;                    /* must be 16 KB-aligned */
            window = (phys - frame) / 0x400u;
        } else {
            window = phys;
        }
        if (window >= g_ems_win_avail) return EMS_ERR_PHYS_RANGE; /* incl. pinned */

        /* 50h is the 4.0 unmap API: logical==EMS_PAGE_UNMAP physically disables
         * the window via the internal helper (drives the backend to write
         * unmap_value, not a bare g_window poke); else map via the 44h path. */
        if (logical == EMS_PAGE_UNMAP)
            rc = window_set(EMS_NIL, (unsigned char) window);
        else
            rc = ems_map_page(handle, logical, (unsigned char) window);
        if (rc != EMS_OK) return rc;
    }
    return EMS_OK;
}

#ifdef __WATCOMC__
#pragma code_seg ( )                      /* back to default _TEXT (resident) */
#endif

/*============================================================================
 * INT 67h dispatcher
 *
 * Decodes AH and marshals the manager results back into the register block per
 * the LIM calling convention. The asm trampoline (ems67.asm) loads the real
 * CPU registers into *r before the call and copies them back to the client
 * afterward; everything between is this pure, host-testable switch.
 *
 * Register map by function (status always returned in AH):
 *   40h Status            -> AH
 *   41h Frame Segment     -> BX = segment
 *   42h Page Count        -> BX = unallocated, DX = total
 *   43h Allocate          BX = pages           -> DX = handle
 *   44h Map               AL = window, BX = logical page, DX = handle
 *   45h Deallocate        DX = handle
 *   46h Version           -> AL = version (BCD)
 *   47h Save Page Map     DX = handle
 *   48h Restore Page Map  DX = handle
 *   4Bh Handle Count      -> BX = count
 *   4Ch Handle Pages      DX = handle          -> BX = pages
 *   4Dh All Handle Pages  ES:DI = buffer        -> BX = count, buffer filled
 *   53h Get/Set Name      AL=00 DX,ES:DI<-name / AL=01 DX,DS:SI->name
 *   54h Handle Directory  AL=00 ES:DI<-dir,AL=cnt / 01 DS:SI->name,DX=h / 02 BX=total
 *   57h Move/Exchange     AL=00 move / 01 exchange; DS:SI -> 18-byte request
 *
 * Client buffers (ES:DI / DS:SI) are reached through the ems_conv seam, which
 * is a far-pointer copy on target and the simulated address space on the host
 * -- so the whole marshalling, buffers included, stays host-testable.
 *============================================================================*/
static void ems_set_ah(ems_regs_t *r, unsigned char status)
{
    r->ax = (unsigned int)((r->ax & 0x00FFu) | ((unsigned int)status << 8));
}

/*--- little-endian client-buffer access via the conv seam ------------------*/
static unsigned int get_byte(unsigned int seg, unsigned int off)
{
    unsigned char b;
    ems_conv_read(seg, off, &b, 1u);
    return b;
}

static unsigned int get_word(unsigned int seg, unsigned int off)
{
    unsigned char w[2];
    ems_conv_read(seg, off, w, 2u);
    return (unsigned int)(w[0] | (w[1] << 8));
}

static void put_word(unsigned int seg, unsigned int off, unsigned int val)
{
    unsigned char w[2];
    w[0] = (unsigned char)(val & 0xFFu);
    w[1] = (unsigned char)((val >> 8) & 0xFFu);
    ems_conv_write(seg, off, w, 2u);
}

void ems_dispatch(ems_regs_t *r)
{
    unsigned char fn = (unsigned char)(r->ax >> 8);
    unsigned int  a, b;
    unsigned char st, v;

    /* lean 3.2 mode: the six 4.0 functions are refused -- their handler code
     * (CODE40) was reclaimed at INIT, so we must never reach those arms. */
    if (g_ems_level < EMS_VERSION_BCD && ems_is_40_fn(fn)) {
        ems_set_ah(r, EMS_ERR_UNDEF_FUNCTION);
        return;
    }

    switch (fn) {
    case EMS_FN_STATUS:                       /* 40h */
        ems_set_ah(r, ems_status());
        break;

    case EMS_FN_FRAME_SEG:                    /* 41h */
        r->bx = ems_frame_segment();
        ems_set_ah(r, EMS_OK);
        break;

    case EMS_FN_PAGE_COUNT:                   /* 42h: BX=avail, DX=total */
        ems_page_count(&a, &b);               /* a=total, b=avail        */
        r->bx = b;
        r->dx = a;
        ems_set_ah(r, EMS_OK);
        break;

    case EMS_FN_ALLOC:                        /* 43h: BX=pages -> DX=handle */
        st = ems_alloc(r->bx, &a);
        if (st == EMS_OK) r->dx = a;
        ems_set_ah(r, st);
        break;

    case EMS_FN_MAP:                          /* 44h: AL=window, BX=logical, DX=handle */
        ems_set_ah(r, ems_map_page(r->dx, r->bx, (unsigned char)(r->ax & 0x00FFu)));
        break;

    case EMS_FN_DEALLOC:                      /* 45h: DX=handle */
        ems_set_ah(r, ems_dealloc(r->dx));
        break;

    case EMS_FN_VERSION:                      /* 46h: -> AL=version */
        ems_version(&v);
        r->ax = (unsigned int)(((unsigned int)EMS_OK << 8) | v);
        break;

    case EMS_FN_SAVE_MAP:                     /* 47h: DX=handle */
        ems_set_ah(r, ems_save_map(r->dx));
        break;

    case EMS_FN_RESTORE_MAP:                  /* 48h: DX=handle */
        ems_set_ah(r, ems_restore_map(r->dx));
        break;

    case EMS_FN_HANDLE_COUNT:                 /* 4Bh: -> BX=count */
        ems_handle_count(&a);
        r->bx = a;
        ems_set_ah(r, EMS_OK);
        break;

    case EMS_FN_HANDLE_PAGES:                 /* 4Ch: DX=handle -> BX=pages */
        st = ems_handle_pages(r->dx, &a);
        if (st == EMS_OK) r->bx = a;
        ems_set_ah(r, st);
        break;

    case EMS_FN_ALL_PAGES: {                  /* 4Dh: ES:DI <- {handle,pages} pairs, BX=count */
        unsigned int h, cnt = 0, di = r->di;
        for (h = 1; h < EMS_MAX_HANDLES; h++) {
            if (!g_handle[h].used) continue;
            put_word(r->es, di, h);                 di += 2u;
            put_word(r->es, di, g_handle[h].count); di += 2u;
            cnt++;
        }
        r->bx = cnt;
        ems_set_ah(r, EMS_OK);
        break;
    }

    case EMS_FN_HANDLE_NAME: {                /* 53h: AL=00 get / 01 set */
        unsigned char sub = (unsigned char)(r->ax & 0x00FFu);
        char nm[EMS_HANDLE_NAME_LEN];
        if (sub == EMS_SUB_NAME_GET) {        /* DX=handle -> ES:DI = name */
            st = ems_get_name(r->dx, nm);
            if (st == EMS_OK)
                ems_conv_write(r->es, r->di, nm, EMS_HANDLE_NAME_LEN);
            ems_set_ah(r, st);
        } else if (sub == EMS_SUB_NAME_SET) { /* DX=handle, DS:SI -> name */
            ems_conv_read(r->ds, r->si, nm, EMS_HANDLE_NAME_LEN);
            ems_set_ah(r, ems_set_name(r->dx, nm));
        } else {
            ems_set_ah(r, EMS_ERR_SUBFUNCTION);
        }
        break;
    }

    case EMS_FN_HANDLE_DIR: {                 /* 54h: AL=00 dir / 01 search / 02 count */
        unsigned char sub = (unsigned char)(r->ax & 0x00FFu);
        if (sub == EMS_SUB_DIR_GET_ALL) {     /* ES:DI <- {handle,name} entries, AL=count */
            unsigned int h, cnt = 0, di = r->di;
            for (h = 1; h < EMS_MAX_HANDLES; h++) {
                if (!g_handle[h].used) continue;
                put_word(r->es, di, h); di += 2u;
                ems_conv_write(r->es, di, g_handle[h].name, EMS_HANDLE_NAME_LEN);
                di += EMS_HANDLE_NAME_LEN;
                cnt++;
            }
            r->ax = (unsigned int)(((unsigned int)EMS_OK << 8) | (cnt & 0xFFu));
        } else if (sub == EMS_SUB_DIR_SEARCH) {   /* DS:SI -> name, DX = handle */
            char nm[EMS_HANDLE_NAME_LEN];
            ems_conv_read(r->ds, r->si, nm, EMS_HANDLE_NAME_LEN);
            st = ems_find_name(nm, &a);
            if (st == EMS_OK) r->dx = a;
            ems_set_ah(r, st);
        } else if (sub == EMS_SUB_DIR_COUNT) {    /* BX = total handles */
            ems_total_handles(&a);
            r->bx = a;
            ems_set_ah(r, EMS_OK);
        } else {
            ems_set_ah(r, EMS_ERR_SUBFUNCTION);
        }
        break;
    }

    case EMS_FN_MOVE_REGION: {                /* 57h: AL=00 move / 01 exchange; DS:SI -> request */
        unsigned char sub = (unsigned char)(r->ax & 0x00FFu);
        ems_move_t m;
        if (sub != EMS_SUB_MOVE && sub != EMS_SUB_EXCHANGE) {
            ems_set_ah(r, EMS_ERR_SUBFUNCTION);
            break;
        }
        m.length       = (unsigned long)get_word(r->ds, r->si + 0u)
                       | ((unsigned long)get_word(r->ds, r->si + 2u) << 16);
        m.src_type     = (unsigned char)get_byte(r->ds, r->si + 4u);
        m.src_handle   = get_word(r->ds, r->si + 5u);
        m.src_offset   = get_word(r->ds, r->si + 7u);
        m.src_page_seg = get_word(r->ds, r->si + 9u);
        m.dst_type     = (unsigned char)get_byte(r->ds, r->si + 11u);
        m.dst_handle   = get_word(r->ds, r->si + 12u);
        m.dst_offset   = get_word(r->ds, r->si + 14u);
        m.dst_page_seg = get_word(r->ds, r->si + 16u);
        ems_set_ah(r, ems_move(&m, sub == EMS_SUB_EXCHANGE));
        break;
    }

    case EMS_FN_PAGE_MAP: {                   /* 4Eh: AL=00 get/01 set/02 get+set/03 size */
        unsigned char sub = (unsigned char)(r->ax & 0x00FFu);
        unsigned int snap[EMS_PHYS_PAGES], w;
        switch (sub) {
        case EMS_SUB_PMAP_GET:                /* ES:DI <- current map (4 words) */
            ems_phys_snapshot(snap);
            for (w = 0; w < EMS_PHYS_PAGES; w++) put_word(r->es, r->di + w * 2u, snap[w]);
            ems_set_ah(r, EMS_OK);
            break;
        case EMS_SUB_PMAP_SET:                /* DS:SI -> new map */
            for (w = 0; w < EMS_PHYS_PAGES; w++) snap[w] = get_word(r->ds, r->si + w * 2u);
            ems_set_ah(r, ems_phys_restore(snap));
            break;
        case EMS_SUB_PMAP_GETSET: {           /* ES:DI <- current, DS:SI -> new (alias-safe!) */
            unsigned int newmap[EMS_PHYS_PAGES];
            for (w = 0; w < EMS_PHYS_PAGES; w++) newmap[w] = get_word(r->ds, r->si + w * 2u);
            ems_phys_snapshot(snap);
            for (w = 0; w < EMS_PHYS_PAGES; w++) put_word(r->es, r->di + w * 2u, snap[w]);
            ems_set_ah(r, ems_phys_restore(newmap));
            break;
        }
        case EMS_SUB_PMAP_SIZE:               /* AL = save-array size in bytes */
            r->ax = (unsigned int)(((unsigned int)EMS_OK << 8) | (EMS_PHYS_PAGES * 2u));
            break;
        default:
            ems_set_ah(r, EMS_ERR_SUBFUNCTION);
            break;
        }
        break;
    }

    case EMS_FN_MAP_MULTI: {                  /* 50h: DX=handle, CX=count, DS:SI=array */
        unsigned char sub = (unsigned char)(r->ax & 0x00FFu);
        unsigned int pairs[2 * EMS_PHYS_PAGES];
        unsigned int cnt = r->cx, i;
        if (sub != EMS_SUB_MAP_BY_PAGE && sub != EMS_SUB_MAP_BY_SEG) {
            ems_set_ah(r, EMS_ERR_SUBFUNCTION);
            break;
        }
        /* Validate handle BEFORE count range check and BEFORE dereferencing DS:SI */
        if (!handle_ok(r->dx)) {
            ems_set_ah(r, EMS_ERR_INVALID_HANDLE);
            break;
        }
        if (cnt > EMS_PHYS_PAGES) {           /* only four windows exist */
            ems_set_ah(r, EMS_ERR_PHYS_RANGE);
            break;
        }
        for (i = 0; i < cnt; i++) {
            pairs[2 * i]     = get_word(r->ds, r->si + i * 4u + 0u);   /* logical  */
            pairs[2 * i + 1] = get_word(r->ds, r->si + i * 4u + 2u);   /* physical */
        }
        ems_set_ah(r, ems_map_multi(r->dx, cnt, pairs, sub == EMS_SUB_MAP_BY_SEG));
        break;
    }

    case EMS_FN_MAPPABLE: {                   /* 58h: AL=00 get array (ES:DI),CX=cnt / 01 CX=cnt */
        unsigned char sub = (unsigned char)(r->ax & 0x00FFu);
        unsigned int n, w, di = r->di, frame = ems_frame_segment();
        ems_mappable_count(&n);
        if (sub == EMS_SUB_MAPARR_GET) {
            for (w = 0; w < n; w++) {
                put_word(r->es, di, (unsigned int)(frame + w * 0x400u)); di += 2u; /* segment */
                put_word(r->es, di, w);                                  di += 2u; /* page #  */
            }
            r->cx = n;
            ems_set_ah(r, EMS_OK);
        } else if (sub == EMS_SUB_MAPARR_COUNT) {
            r->cx = n;
            ems_set_ah(r, EMS_OK);
        } else {
            ems_set_ah(r, EMS_ERR_SUBFUNCTION);
        }
        break;
    }

    default:
        ems_set_ah(r, EMS_ERR_UNDEF_FUNCTION);
        break;
    }
}
