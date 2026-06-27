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
    unsigned int  count;   /* logical pages owned                            */
    unsigned int  first;   /* head of the board-page chain / NIL             */
    unsigned char saved;   /* a page-map snapshot is held                    */
    unsigned int  save[EMS_PHYS_PAGES];  /* snapshot of the window map        */
} g_handle[EMS_MAX_HANDLES];

/*--- current window map ----------------------------------------------------*/
static unsigned int g_window[EMS_PHYS_PAGES]; /* board page in each window/NIL */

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
void ems_init(void)
{
    unsigned int i;

    for (i = 0; i < EMS_MAX_PAGES; i++) {
        g_owner[i] = 0;
        g_link[i]  = EMS_NIL;
    }
    for (i = 0; i < EMS_MAX_HANDLES; i++) {
        g_handle[i].used  = 0;
        g_handle[i].count = 0;
        g_handle[i].first = EMS_NIL;
        g_handle[i].saved = 0;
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

    if (pages == 0)            return EMS_ERR_ZERO_PAGES;
    if (pages > g_total_pages) return EMS_ERR_TOTAL_EXCEEDED;
    if (pages > g_free)        return EMS_ERR_AVAIL_EXCEEDED;

    for (h = 1; h < EMS_MAX_HANDLES; h++)
        if (!g_handle[h].used) break;
    if (h >= EMS_MAX_HANDLES)  return EMS_ERR_NO_HANDLES;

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
    g_handle[h].count = pages;
    g_handle[h].saved = 0;
    g_free -= pages;

    if (handle) *handle = h;
    return EMS_OK;
}

/*============================================================================
 * fn 44h - Map Handle Page (logical page of handle -> physical window)
 *============================================================================*/
unsigned char ems_map_page(unsigned int handle, unsigned int logical, unsigned char window)
{
    unsigned int board;
    unsigned char rc;

    if (!handle_ok(handle))            return EMS_ERR_INVALID_HANDLE;
    if (window >= EMS_PHYS_PAGES)      return EMS_ERR_PHYS_RANGE;
    if (logical >= g_handle[handle].count) return EMS_ERR_LOG_RANGE;
    if (g_backend == 0)                return EMS_ERR_HARDWARE;

    board = nth_board_page(g_handle[handle].first, logical);
    if (board == EMS_NIL)              return EMS_ERR_INTERNAL;

    rc = g_backend(board, window);
    if (rc != EMS_OK)                  return rc;

    g_window[window] = board;
    return EMS_OK;
}

/*============================================================================
 * fn 45h - Deallocate Pages (free a handle)
 *============================================================================*/
unsigned char ems_dealloc(unsigned int handle)
{
    unsigned int p, next;

    if (!handle_ok(handle)) return EMS_ERR_INVALID_HANDLE;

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
    return EMS_OK;
}

/*============================================================================
 * fn 46h - Get EMM Version (packed BCD)
 *============================================================================*/
unsigned char ems_version(unsigned char *bcd)
{
    if (bcd) *bcd = EMS_VERSION_BCD;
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
    unsigned int w, board;
    unsigned char rc;

    if (!handle_ok(handle))      return EMS_ERR_INVALID_HANDLE;
    if (!g_handle[handle].saved) return EMS_ERR_RESTORE_NONE;

    for (w = 0; w < EMS_PHYS_PAGES; w++) {
        board = g_handle[handle].save[w];
        if (board != EMS_NIL && g_backend != 0) {
            rc = g_backend(board, (unsigned char) w);
            if (rc != EMS_OK) return rc;
        }
        g_window[w] = board;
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
 *   4Dh All Handle Pages  ES:DI = buffer        -> BX = count
 *
 * The 4Dh buffer fill (writing the handle/page array through ES:DI) needs a far
 * pointer and is performed in the resident wiring increment; here we report the
 * active-handle count in BX so callers can size the buffer.
 *============================================================================*/
static void ems_set_ah(ems_regs_t *r, unsigned char status)
{
    r->ax = (unsigned int)((r->ax & 0x00FFu) | ((unsigned int)status << 8));
}

void ems_dispatch(ems_regs_t *r)
{
    unsigned char fn = (unsigned char)(r->ax >> 8);
    unsigned int  a, b;
    unsigned char st, v;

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

    case EMS_FN_ALL_PAGES:                    /* 4Dh: -> BX=count (buffer fill: wiring increment) */
        ems_all_handle_pages(0, 0, 0, &a);
        r->bx = a;
        ems_set_ah(r, EMS_OK);
        break;

    default:
        ems_set_ah(r, EMS_ERR_UNDEF_FUNCTION);
        break;
    }
}
