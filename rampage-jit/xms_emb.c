/*============================================================================
 * xms_emb.c - XMS extended-memory-block manager (handle table + allocator)
 *
 * A KB-granular first-fit allocator with coalescing over the linear extended
 * pool, plus the handle table and the EMB API (fn 08h-0Fh). Block moves (0Bh)
 * validate uniformly, resolve both endpoints to 24-bit linear addresses, and
 * transfer through a backend that is INT 15h AH=87h on the DOS target and a
 * memmove over host model arrays off-target (so the move logic is
 * byte-verifiable). Handles are 1-based; handle 0 in a move = conventional
 * memory (offset is a far pointer). Lock returns the linear == physical address
 * (286: no paging).
 *
 * Bring-up scope (correctness-first): no compaction yet -- a grow-realloc that
 * cannot extend in place fails 0xA0 even if total free is sufficient but
 * fragmented; the LOADALL mover (Phase 4) will add relocation. The INT 15h/87h
 * DOS backend is written to spec but UNTESTED until 86Box validation.
 *============================================================================*/

#include "xms.h"
#include <string.h>           /* memmove / memset */

#if defined(__WATCOMC__)
#include <dos.h>
#endif

#define EMB_NONE  0xFFFFFFFFUL

/*--- handle table + free list ----------------------------------------------*/
typedef struct {
    unsigned char used;
    unsigned char lock;
    unsigned long base_kb;
    unsigned long size_kb;
} emb_handle_t;

typedef struct {
    unsigned long base_kb;
    unsigned long size_kb;
} emb_extent_t;

static emb_handle_t  g_h[XMS_MAX_HANDLES];
static unsigned int  g_nh = 0;
static emb_extent_t  g_free[XMS_MAX_HANDLES + 1];
static int           g_freen = 0;
static unsigned long g_pool_base = 0;   /* KB (used by the host move model) */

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
    for (i = g_freen; i > pos; i--) g_free[i] = g_free[i - 1];
    g_free[pos].base_kb = base;
    g_free[pos].size_kb = size;
    g_freen++;

    /* coalesce with the following extent, then with the preceding one */
    if (pos + 1 < g_freen &&
        g_free[pos].base_kb + g_free[pos].size_kb == g_free[pos + 1].base_kb) {
        g_free[pos].size_kb += g_free[pos + 1].size_kb;
        for (i = pos + 1; i < g_freen - 1; i++) g_free[i] = g_free[i + 1];
        g_freen--;
    }
    if (pos > 0 &&
        g_free[pos - 1].base_kb + g_free[pos - 1].size_kb == g_free[pos].base_kb) {
        g_free[pos - 1].size_kb += g_free[pos].size_kb;
        for (i = pos; i < g_freen - 1; i++) g_free[i] = g_free[i + 1];
        g_freen--;
    }
}

static emb_handle_t *handle_get(unsigned int h)
{
    if (h >= 1 && h <= g_nh && g_h[h - 1].used) return &g_h[h - 1];
    return 0;
}

/*============================================================================
 * Block-move transfer backend (resolved 24-bit linear -> linear)
 *============================================================================*/
#if defined(__WATCOMC__)

/* Build a 286 INT 15h/87h descriptor (8 bytes): limit, base[0:15], base[16:23],
 * access 0x93, reserved word 0. */
static void set_desc(unsigned char *d, unsigned long base, unsigned int limit)
{
    d[0] = (unsigned char)(limit & 0xFF);
    d[1] = (unsigned char)((limit >> 8) & 0xFF);
    d[2] = (unsigned char)(base & 0xFF);
    d[3] = (unsigned char)((base >> 8) & 0xFF);
    d[4] = (unsigned char)((base >> 16) & 0xFF);
    d[5] = 0x93;
    d[6] = 0;
    d[7] = 0;
}

/* DOS bring-up mover: INT 15h AH=87h between two 24-bit linear addresses, in
 * <=32 KB chunks (descriptor limit is 16-bit). UNTESTED until 86Box. */
static int xms_xfer(unsigned long dst, unsigned long src, unsigned long len, unsigned char *err)
{
    union REGS  r;
    struct SREGS sr;
    unsigned char gdt[48];
    unsigned char far *p = gdt;

    while (len > 0) {
        unsigned int chunk = (len > 0x8000UL) ? 0x8000U : (unsigned int) len;
        memset(gdt, 0, sizeof(gdt));
        set_desc(gdt + 0x10, src, chunk - 1);     /* source descriptor      */
        set_desc(gdt + 0x18, dst, chunk - 1);     /* destination descriptor */

        segread(&sr);
        sr.es     = FP_SEG(p);
        r.x.si    = FP_OFF(p);
        r.h.ah    = 0x87;
        r.x.cx    = (unsigned int)(chunk >> 1);   /* word count */
        int86x(0x15, &r, &r, &sr);
        if (r.x.cflag || r.h.ah) {
            if (err) *err = (r.h.ah == 0x03) ? XMS_ERR_A20 :
                            (r.h.ah == 0x01) ? XMS_ERR_PARITY : XMS_ERR_GENERAL;
            return 0;
        }
        src += chunk;
        dst += chunk;
        len -= chunk;
    }
    return 1;
}

#else  /* ---- host model: extended pool + conventional window, memmove ---- */

#define HOST_EXT_CAP   (256UL * 1024UL)
#define HOST_CONV_CAP  (128UL * 1024UL)
static unsigned char g_host_ext[HOST_EXT_CAP];
static unsigned char g_host_conv[HOST_CONV_CAP];

unsigned char *xms_host_ext(void)  { return g_host_ext; }
unsigned char *xms_host_conv(void) { return g_host_conv; }

static unsigned char *host_ptr(unsigned long linear, unsigned long len)
{
    unsigned long pool_base = g_pool_base * 1024UL;
    if (linear >= pool_base) {
        unsigned long off = linear - pool_base;
        if (off + len > HOST_EXT_CAP) return 0;
        return &g_host_ext[off];
    }
    if (linear + len > HOST_CONV_CAP) return 0;
    return &g_host_conv[linear];
}

static int xms_xfer(unsigned long dst, unsigned long src, unsigned long len, unsigned char *err)
{
    unsigned char *d = host_ptr(dst, len);
    unsigned char *s = host_ptr(src, len);
    if (!d || !s) { if (err) *err = XMS_ERR_GENERAL; return 0; }
    memmove(d, s, (size_t) len);     /* memmove: correct even for overlap */
    return 1;
}

#endif

/*============================================================================
 * EMB API
 *============================================================================*/
int xms_emb_init(unsigned long base_kb, unsigned long size_kb, unsigned int num_handles)
{
    unsigned int i;
    if (num_handles > XMS_MAX_HANDLES) num_handles = XMS_MAX_HANDLES;
    g_nh = num_handles;
    for (i = 0; i < XMS_MAX_HANDLES; i++) {
        g_h[i].used = 0; g_h[i].lock = 0; g_h[i].base_kb = 0; g_h[i].size_kb = 0;
    }
    g_pool_base = base_kb;
    g_freen = 0;
    if (size_kb > 0) {
        g_free[0].base_kb = base_kb;
        g_free[0].size_kb = size_kb;
        g_freen = 1;
    }
    return 1;
}

int xms_emb_query_free(unsigned long *largest_kb, unsigned long *total_kb)
{
    int i;
    unsigned long largest = 0, total = 0;
    for (i = 0; i < g_freen; i++) {
        total += g_free[i].size_kb;
        if (g_free[i].size_kb > largest) largest = g_free[i].size_kb;
    }
    if (largest_kb) *largest_kb = largest;
    if (total_kb)   *total_kb   = total;
    return 1;
}

int xms_emb_alloc(unsigned long size_kb, unsigned int *handle, unsigned char *err)
{
    unsigned int i;
    unsigned long base;
    for (i = 0; i < g_nh; i++) if (!g_h[i].used) break;
    if (i == g_nh) { if (err) *err = XMS_ERR_NO_HANDLES; return 0; }   /* 0xA1 */

    if (size_kb == 0) {
        g_h[i].used = 1; g_h[i].lock = 0; g_h[i].base_kb = 0; g_h[i].size_kb = 0;
        if (handle) *handle = i + 1;
        if (err) *err = 0;
        return 1;
    }
    base = extent_alloc(size_kb);
    if (base == EMB_NONE) { if (err) *err = XMS_ERR_NO_EXT_MEM; return 0; }  /* 0xA0 */
    g_h[i].used = 1; g_h[i].lock = 0; g_h[i].base_kb = base; g_h[i].size_kb = size_kb;
    if (handle) *handle = i + 1;
    if (err) *err = 0;
    return 1;
}

int xms_emb_free(unsigned int handle, unsigned char *err)
{
    emb_handle_t *h = handle_get(handle);
    if (!h)       { if (err) *err = XMS_ERR_INVALID_HANDLE; return 0; }  /* 0xA2 */
    if (h->lock)  { if (err) *err = XMS_ERR_LOCKED;         return 0; }  /* 0xAB */
    extent_free(h->base_kb, h->size_kb);
    h->used = 0; h->lock = 0; h->base_kb = 0; h->size_kb = 0;
    if (err) *err = 0;
    return 1;
}

int xms_emb_lock(unsigned int handle, unsigned long *linear, unsigned char *err)
{
    emb_handle_t *h = handle_get(handle);
    if (!h)            { if (err) *err = XMS_ERR_INVALID_HANDLE; return 0; }  /* 0xA2 */
    if (h->lock == 0xFF) { if (err) *err = XMS_ERR_LOCK_OVERFLOW; return 0; } /* 0xAC */
    h->lock++;
    if (linear) *linear = h->base_kb * 1024UL;     /* 286: linear == physical */
    if (err) *err = 0;
    return 1;
}

int xms_emb_unlock(unsigned int handle, unsigned char *err)
{
    emb_handle_t *h = handle_get(handle);
    if (!h)           { if (err) *err = XMS_ERR_INVALID_HANDLE; return 0; }  /* 0xA2 */
    if (h->lock == 0) { if (err) *err = XMS_ERR_NOT_LOCKED;     return 0; }  /* 0xAA */
    h->lock--;
    if (err) *err = 0;
    return 1;
}

int xms_emb_info(unsigned int handle, unsigned char *lock_count,
                 unsigned int *free_handles, unsigned long *size_kb, unsigned char *err)
{
    emb_handle_t *h = handle_get(handle);
    unsigned int i, freeh = 0;
    if (!h) { if (err) *err = XMS_ERR_INVALID_HANDLE; return 0; }  /* 0xA2 */
    for (i = 0; i < g_nh; i++) if (!g_h[i].used) freeh++;
    if (lock_count)   *lock_count   = h->lock;
    if (free_handles) *free_handles = freeh;
    if (size_kb)      *size_kb      = h->size_kb;
    if (err) *err = 0;
    return 1;
}

int xms_emb_realloc(unsigned int handle, unsigned long new_kb, unsigned char *err)
{
    emb_handle_t *h = handle_get(handle);
    if (!h)      { if (err) *err = XMS_ERR_INVALID_HANDLE; return 0; }  /* 0xA2 */
    if (h->lock) { if (err) *err = XMS_ERR_LOCKED;         return 0; }  /* 0xAB */

    if (new_kb == h->size_kb) { if (err) *err = 0; return 1; }

    if (new_kb < h->size_kb) {                       /* shrink: return the tail */
        if (new_kb == 0) {
            extent_free(h->base_kb, h->size_kb);
            h->base_kb = 0;
        } else {
            extent_free(h->base_kb + new_kb, h->size_kb - new_kb);
        }
        h->size_kb = new_kb;
        if (err) *err = 0;
        return 1;
    } else {                                          /* grow */
        if (h->size_kb == 0) {                        /* fresh allocation */
            unsigned long base = extent_alloc(new_kb);
            if (base == EMB_NONE) { if (err) *err = XMS_ERR_NO_EXT_MEM; return 0; }
            h->base_kb = base; h->size_kb = new_kb;
            if (err) *err = 0;
            return 1;
        } else {                                      /* extend in place if possible */
            unsigned long need = new_kb - h->size_kb;
            unsigned long want = h->base_kb + h->size_kb;
            int i, j;
            for (i = 0; i < g_freen; i++) {
                if (g_free[i].base_kb == want && g_free[i].size_kb >= need) {
                    g_free[i].base_kb += need;
                    g_free[i].size_kb -= need;
                    if (g_free[i].size_kb == 0) {
                        for (j = i; j < g_freen - 1; j++) g_free[j] = g_free[j + 1];
                        g_freen--;
                    }
                    h->size_kb = new_kb;
                    if (err) *err = 0;
                    return 1;
                }
            }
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
        *linear = seg * 16UL + off;
        return 1;
    } else {
        emb_handle_t *h = handle_get(handle);
        if (!h) { if (err) *err = err_handle; return 0; }
        if (offset + length > h->size_kb * 1024UL) { if (err) *err = err_offset; return 0; }
        *linear = h->base_kb * 1024UL + offset;
        return 1;
    }
}

int xms_emb_move(const xms_move_t *m, unsigned char *err)
{
    unsigned long src_lin, dst_lin;
    if (!m)              { if (err) *err = XMS_ERR_GENERAL; return 0; }
    if (m->length & 1UL) { if (err) *err = XMS_ERR_LENGTH;  return 0; }  /* 0xA7 odd */
    if (m->length == 0)  { if (err) *err = 0; return 1; }                /* no-op */

    if (!resolve(m->src_handle, m->src_offset, m->length, &src_lin,
                 XMS_ERR_SRC_HANDLE, XMS_ERR_SRC_OFFSET, err)) return 0;
    if (!resolve(m->dst_handle, m->dst_offset, m->length, &dst_lin,
                 XMS_ERR_DST_HANDLE, XMS_ERR_DST_OFFSET, err)) return 0;

    if (!xms_xfer(dst_lin, src_lin, m->length, err)) return 0;
    if (err) *err = 0;
    return 1;
}
