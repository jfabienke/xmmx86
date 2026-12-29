/*============================================================================
 * dma_alloc.c - DMA-safe extended-memory allocator (XDMABUF)
 *
 * A byte-granular, constraint-aware first-fit allocator over the XDMABUF pool
 * reserved out-of-band from the extended memory before it is published to XMS
 * (see DMA_NIC_ARCHITECTURE.md). Every allocation is physically contiguous,
 * pinned for its lifetime (never compacted/relocated), placed below max_phys
 * (the 24-bit ISA ceiling for bus masters), aligned, and -- if a non-zero
 * boundary is given -- guaranteed not to cross it. These are the guarantees an
 * ISA bus-master NIC descriptor needs.
 *
 * Return convention: 0 = ok, -1 = failure (no placement / unknown handle).
 *============================================================================*/

#include "dma.h"

#define DMA_MAX_BUFS 32
#define DMA_FREE_MAX (DMA_MAX_BUFS * 2 + 2)

#if defined(__WATCOMC__)
static unsigned int da_irq_save_cli(void);
#pragma aux da_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void da_irq_restore(unsigned int f);
#pragma aux da_irq_restore = "push ax" "popf" parm [ax];
#endif

typedef struct {
    unsigned long base;
    unsigned long size;
} dma_ext_t;

typedef struct {
    unsigned char used;
    unsigned long base;
    unsigned long size;
    unsigned int  handle;
} dma_rec_t;

static dma_ext_t     g_free[DMA_FREE_MAX];
static int           g_freen = 0;
static dma_rec_t     g_recs[DMA_MAX_BUFS];
static unsigned int  g_next_handle = 1;

/*--- free-extent helpers (bytes) -------------------------------------------*/
static void free_insert(unsigned long base, unsigned long size)
{
    int i, pos;
    if (size == 0) return;

    pos = g_freen;
    for (i = 0; i < g_freen; i++) if (g_free[i].base > base) { pos = i; break; }

    /* Merge directly with adjacent extent(s) before consuming a new slot. */
    if (pos > 0 && g_free[pos - 1].base + g_free[pos - 1].size == base) {
        g_free[pos - 1].size += size;
        if (pos < g_freen &&
            g_free[pos - 1].base + g_free[pos - 1].size == g_free[pos].base) {
            g_free[pos - 1].size += g_free[pos].size;
            for (i = pos; i < g_freen - 1; i++) g_free[i] = g_free[i + 1];
            g_freen--;
        }
        return;
    }
    if (pos < g_freen && base + size == g_free[pos].base) {
        g_free[pos].base = base;
        g_free[pos].size += size;
        return;
    }

    if (g_freen >= DMA_FREE_MAX) return;
    for (i = g_freen; i > pos; i--) g_free[i] = g_free[i - 1];
    g_free[pos].base = base;
    g_free[pos].size = size;
    g_freen++;
}

/* remove [base,len) from free extent idx, returning the surrounding gaps */
static void carve(int idx, unsigned long base, unsigned long len)
{
    unsigned long ext_base = g_free[idx].base;
    unsigned long ext_end  = g_free[idx].base + g_free[idx].size;
    unsigned long head = base - ext_base;
    unsigned long tail = ext_end - (base + len);
    int j;
    for (j = idx; j < g_freen - 1; j++) g_free[j] = g_free[j + 1];
    g_freen--;
    if (head > 0) free_insert(ext_base, head);
    if (tail > 0) free_insert(base + len, tail);
}

/* Overflow-safe align up: returns 0 (invalid) on 32-bit wraparound. */
static int align_up_safe(unsigned long v, unsigned long a, unsigned long *out)
{
    unsigned long rem;
    if (a <= 1UL) { *out = v; return 1; }
    rem = v % a;
    if (rem == 0UL) { *out = v; return 1; }
    if (a - rem > 0xFFFFFFFFUL - v) return 0;
    *out = v + (a - rem);
    return 1;
}

/* Overflow-safe boundary check for [base, base+len). */
static int crosses(unsigned long base, unsigned long len, unsigned long b)
{
    if (b == 0UL || len == 0UL) return 0;
    if (len - 1UL > 0xFFFFFFFFUL - base) return 1;
    return (base / b) != ((base + len - 1UL) / b);
}

static unsigned int next_unique_handle(void)
{
    int i, taken;
    for (;;) {
        unsigned int cand = g_next_handle++;
        if (cand == 0u) continue;                    /* never hand out handle 0 */
        taken = 0;
        for (i = 0; i < DMA_MAX_BUFS; i++) {
            if (g_recs[i].used && g_recs[i].handle == cand) { taken = 1; break; }
        }
        if (!taken) return cand;
    }
}

/*--- API -------------------------------------------------------------------*/
int dma_pool_init(unsigned long base_phys, unsigned long size_bytes)
{
    int i;
    for (i = 0; i < DMA_MAX_BUFS; i++) g_recs[i].used = 0;
    g_freen = 0;
    if (size_bytes > 0) {
        g_free[0].base = base_phys;
        g_free[0].size = size_bytes;
        g_freen = 1;
    }
    g_next_handle = 1;
    return 0;
}

unsigned long dma_pool_free(void)
{
    int i;
    unsigned long total = 0;
    for (i = 0; i < g_freen; i++) total += g_free[i].size;
    return total;
}

int dma_alloc(const dma_constraints_t *c, dma_xmem_buf_t *out)
{
    unsigned long len, align, maxp, minp, bnd;
    int i, slot;
#if defined(__WATCOMC__)
    unsigned int flags;
#endif

    if (!c || !out) return -1;
    len = (unsigned long) c->len;
    if (len == 0UL) return -1;

    align = c->alignment ? (unsigned long) c->alignment : 1UL;
    maxp  = c->max_phys  ? (unsigned long) c->max_phys  : DMA_ISA_MAX_PHYS;
    minp  = (unsigned long) c->min_phys;
    bnd   = (unsigned long) c->boundary;
    if (bnd && len > bnd) return -1;                /* cannot fit inside any boundary window */

#if defined(__WATCOMC__)
    flags = da_irq_save_cli();
#endif
    slot = -1;
    for (i = 0; i < DMA_MAX_BUFS; i++) if (!g_recs[i].used) { slot = i; break; }
    if (slot < 0) {
#if defined(__WATCOMC__)
        da_irq_restore(flags);
#endif
        return -1;
    }

    for (i = 0; i < g_freen; i++) {
        unsigned long ext_base = g_free[i].base;
        unsigned long ext_end  = g_free[i].base + g_free[i].size;
        unsigned long base;

        if (!align_up_safe(ext_base, align, &base)) continue;
        if (base < minp && !align_up_safe(minp, align, &base)) continue;
        /* L1: advance across multiple boundaries if needed (handles non-power-
         * of-two boundary vs alignment combinations, e.g. align=4, bnd=6, len=6). */
        {
            int fit = 1;
            while (bnd && crosses(base, len, bnd)) {
                unsigned long next_b = ((base / bnd) + 1UL) * bnd;
                if (next_b <= base) { fit = 0; break; }
                if (!align_up_safe(next_b, align, &base)) { fit = 0; break; }
                if (len > ext_end || base > ext_end - len) { fit = 0; break; }
                if (len > maxp    || base > maxp - len)    { fit = 0; break; }
            }
            if (!fit) continue;
        }
        if (base < ext_base) continue;
        if (len > ext_end || base > ext_end - len) continue;   /* overflow-safe fit */
        if (len > maxp    || base > maxp - len)    continue;   /* overflow-safe ceiling */

        carve(i, base, len);
        g_recs[slot].used   = 1;
        g_recs[slot].base   = base;
        g_recs[slot].size   = len;
        g_recs[slot].handle = next_unique_handle();

        out->phys     = base;
        out->len      = (unsigned int) len;
        out->align    = (unsigned int) align;
        out->boundary = bnd;
        out->flags    = c->flags;
        out->handle   = g_recs[slot].handle;
        out->pool     = c->pool;
#if defined(__WATCOMC__)
        da_irq_restore(flags);
#endif
        return 0;
    }
#if defined(__WATCOMC__)
    da_irq_restore(flags);
#endif
    return -1;                                       /* no placement satisfies the constraints */
}

int dma_free(const dma_xmem_buf_t *buf)
{
    int i;
#if defined(__WATCOMC__)
    unsigned int flags;
#endif
    if (!buf) return -1;
#if defined(__WATCOMC__)
    flags = da_irq_save_cli();
#endif
    for (i = 0; i < DMA_MAX_BUFS; i++) {
        if (g_recs[i].used && g_recs[i].handle == buf->handle) {
            free_insert(g_recs[i].base, g_recs[i].size);
            g_recs[i].used = 0;
#if defined(__WATCOMC__)
            da_irq_restore(flags);
#endif
            return 0;
        }
    }
#if defined(__WATCOMC__)
    da_irq_restore(flags);
#endif
    return -1;                                       /* unknown handle */
}

/*--- coherency hooks -------------------------------------------------------
 * When dma_mark_noncacheable() succeeded (g_dma_nc_active == 1), the chipset
 * already keeps XDMABUF uncached so sync is a no-op. Otherwise, on 486+ CPUs
 * (detected once via EFLAGS.AC toggle, never run on 286/386 where WBINVD is #UD),
 * flush/invalidate the CPU cache with WBINVD for bus-master coherency (H17). */
static int g_dma_nc_active = 0;
void dma_set_nc_active(int active) { g_dma_nc_active = active ? 1 : 0; }

#if defined(__WATCOMC__) && XMM_TIER >= 2
static int g_dma_cpu486 = -1;
static int dma_detect_486(void);
#pragma aux dma_detect_486 =    \
    ".386"                      \
    "push ecx"                  \
    "pushfd"                    \
    "pop  eax"                  \
    "mov  ecx, eax"             \
    "xor  eax, 00040000h"       \
    "push eax"                  \
    "popfd"                     \
    "pushfd"                    \
    "pop  eax"                  \
    "push ecx"                  \
    "popfd"                     \
    "xor  eax, ecx"             \
    "shr  eax, 18"              \
    "and  ax, 1"                \
    "pop  ecx"                  \
    value  [ax]                 \
    modify [ax];

static void dma_wbinvd(void);
#pragma aux dma_wbinvd =        \
    ".486"                      \
    "wbinvd";

static void dma_sync_hw(void)
{
    if (g_dma_nc_active) return;
    if (g_dma_cpu486 < 0) g_dma_cpu486 = dma_detect_486();
    if (g_dma_cpu486) dma_wbinvd();
}
#endif

void dma_sync_for_device(const dma_xmem_buf_t *buf, int direction)
{
    (void) buf; (void) direction;
#if defined(__WATCOMC__) && XMM_TIER >= 2
    dma_sync_hw();
#endif
}

void dma_sync_for_cpu(const dma_xmem_buf_t *buf, int direction)
{
    (void) buf; (void) direction;
#if defined(__WATCOMC__) && XMM_TIER >= 2
    dma_sync_hw();
#endif
}
