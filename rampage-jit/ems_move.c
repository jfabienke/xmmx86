/*============================================================================
 * ems_move.c - LIM EMS 4.0 Move/Exchange Memory Region (fn 57h), tier-0
 *
 * Copies (or exchanges) a byte region between any combination of conventional
 * and expanded memory, manager-mediated -- the same model as XMS Move (0Bh):
 * no MMU, no protected mode. Expanded operands are reached by mapping the
 * relevant board page into a borrowed page-frame window (via ems_map_page) and
 * accessing the window; the caller's mapping is snapshotted first and restored
 * after. Work is chunked at 16 KB logical-page boundaries so each chunk sees a
 * single, stable mapping, and bytes are shuttled through a tiny stack bounce
 * buffer (no 16 KB temporaries on the engine's small stack).
 *
 * Pure C over the exported manager API + the ems_conv.c byte seam, so it is
 * host data-integrity-testable (test_ems_move.c). See docs/EMS_DESIGN.md s3a.
 *============================================================================*/

#include "ems.h"

/* The whole 57h mover is 4.0-only: place it in CODE40 so the stub can reclaim
 * it at INIT in lean 3.2 mode (see ems_core.c / docs/EMS_DESIGN.md). */
#ifdef __WATCOMC__
#pragma code_seg ( "EMS40_TEXT", "CODE40" )
static unsigned int emv_irq_save_cli(void);
#pragma aux emv_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void emv_irq_restore(unsigned int f);
#pragma aux emv_irq_restore = "push ax" "popf" parm [ax];
#endif

/*--- a running operand cursor ----------------------------------------------*/
typedef struct {
    unsigned char type;    /* EMS_MEM_CONVENTIONAL | EMS_MEM_EXPANDED       */
    unsigned int  handle;  /* EMS handle (expanded only)                    */
    unsigned int  page;    /* EMS: logical page | conv: segment             */
    unsigned int  off;     /* EMS: offset within page (<PAGE) | conv: offset */
} side_t;

/*--- overflow-safe overlap check for [a,a+len) and [b,b+len) ---------------*/
static int ranges_intersect(unsigned long a, unsigned long b, unsigned long len)
{
    if (len == 0) return 0;
    return (a < b) ? ((b - a) < len) : ((a - b) < len);
}

static unsigned long side_linear_base(unsigned char type, unsigned int page_seg,
                                      unsigned int off)
{
    if (type == EMS_MEM_EXPANDED)
        return (unsigned long)page_seg * EMS_PAGE_SIZE + (unsigned long)off;
    return (unsigned long)page_seg * 16UL + (unsigned long)off;
}

/*--- would the two operands touch the same bytes? --------------------------*/
static int regions_overlap(const ems_move_t *m, int *dst_above_src)
{
    unsigned long sa, da;
    if (dst_above_src) *dst_above_src = 0;
    if (m->src_type != m->dst_type) return 0;          /* conv vs ems: disjoint */
    if (m->src_type == EMS_MEM_EXPANDED && m->src_handle != m->dst_handle) return 0;
    sa = side_linear_base(m->src_type, m->src_page_seg, m->src_offset);
    da = side_linear_base(m->dst_type, m->dst_page_seg, m->dst_offset);
    if (!ranges_intersect(sa, da, m->length)) return 0;
    if (dst_above_src) *dst_above_src = (da > sa) ? 1 : 0;
    return 1;
}

/*--- validate one operand against its handle/1MB ceiling -------------------*/
static unsigned char validate_side(unsigned char type, unsigned int handle,
                                   unsigned int off, unsigned int page,
                                   unsigned long length)
{
    unsigned int  count;
    unsigned long endpage;

    if (type == EMS_MEM_CONVENTIONAL) {
        unsigned long base = (unsigned long)page * 16UL + (unsigned long)off;
        /* LIM 4.0: conventional operand must not wrap past 1 MB (0xA2). */
        if (base >= 0x100000UL || length > 0x100000UL - base)
            return EMS_ERR_WRAP_1MB;
        return EMS_OK;
    }

    if (ems_handle_pages(handle, &count) != EMS_OK) return EMS_ERR_INVALID_HANDLE;
    if (off >= EMS_PAGE_SIZE)                        return EMS_ERR_OFFSET_RANGE;
    if (length == 0UL) {
        if (page >= count)                           return EMS_ERR_LOG_RANGE;
        return EMS_OK;
    }
    if (page >= count)                               return EMS_ERR_LEN_EXCEEDS;
    endpage = (unsigned long)page + (off + length - 1UL) / EMS_PAGE_SIZE;
    if (endpage >= count)                            return EMS_ERR_LEN_EXCEEDS;
    return EMS_OK;
}

/*--- bytes remaining before this operand crosses a 16 KB boundary ----------*/
static unsigned int side_room(const side_t *s)
{
    if (s->type == EMS_MEM_EXPANDED) return (unsigned int)(EMS_PAGE_SIZE - s->off);
    return (unsigned int)EMS_PAGE_SIZE;                /* conv: cap chunk at 16 KB */
}

/*--- resolve the cursor to a seg:off, mapping the EMS page into `window` ----*/
static unsigned char map_side(side_t *s, unsigned char window,
                              unsigned int *seg, unsigned int *off)
{
    if (s->type == EMS_MEM_EXPANDED) {
        unsigned char rc = ems_map_page(s->handle, s->page, window);
        if (rc != EMS_OK) return rc;
        *seg = (unsigned int)(ems_frame_segment() + (unsigned int)window * 0x400u);
        *off = s->off;
    } else {
        s->page += (unsigned int)(s->off >> 4);        /* renormalize seg:off */
        s->off  &= 0x000Fu;
        *seg = s->page;
        *off = s->off;
    }
    return EMS_OK;
}

static void side_advance(side_t *s, unsigned int chunk)
{
    s->off += chunk;
    if (s->type == EMS_MEM_EXPANDED)
        while (s->off >= EMS_PAGE_SIZE) { s->off -= EMS_PAGE_SIZE; s->page++; }
}

/*--- move/exchange one chunk through a small bounce buffer -------------------*/
static void bounce(unsigned int dseg, unsigned int doff,
                   unsigned int sseg, unsigned int soff,
                   unsigned int n, int exchange)
{
    unsigned char b1[32], b2[32];
    unsigned int step;
    while (n > 0) {
        step = (n > 32u) ? 32u : n;
        ems_conv_read(sseg, soff, b1, step);
        if (exchange) {
            ems_conv_read(dseg, doff, b2, step);
            ems_conv_write(sseg, soff, b2, step);
        }
        ems_conv_write(dseg, doff, b1, step);
        soff += step; doff += step; n -= step;
    }
}

/*--- reverse bounce copy for overlapping moves where dst > src -------------*/
static void bounce_rev(unsigned int dseg, unsigned int doff,
                       unsigned int sseg, unsigned int soff,
                       unsigned int n)
{
    unsigned char b1[32];
    unsigned int step;
    while (n > 0) {
        step = (n > 32u) ? 32u : n;
        n -= step;
        ems_conv_read(sseg, (unsigned int)(soff + n), b1, step);
        ems_conv_write(dseg, (unsigned int)(doff + n), b1, step);
    }
}

/*--- map a single backward chunk ending at `pos` (1-based) -----------------*/
static unsigned int rev_room(unsigned char type, unsigned long end_lin)
{
    if (type == EMS_MEM_EXPANDED) {
        unsigned int off = (unsigned int)((end_lin - 1UL) % EMS_PAGE_SIZE);
        return off + 1u;
    }
    return (unsigned int)EMS_PAGE_SIZE;
}

static unsigned char map_rev_slice(unsigned char type, unsigned int handle,
                                   unsigned long start_lin, unsigned char window,
                                   unsigned int *seg, unsigned int *off)
{
    if (type == EMS_MEM_EXPANDED) {
        unsigned int page = (unsigned int)(start_lin / EMS_PAGE_SIZE);
        unsigned char rc  = ems_map_page(handle, page, window);
        if (rc != EMS_OK) return rc;
        *seg = (unsigned int)(ems_frame_segment() + (unsigned int)window * 0x400u);
        *off = (unsigned int)(start_lin % EMS_PAGE_SIZE);
    } else {
        *seg = (unsigned int)(start_lin >> 4);
        *off = (unsigned int)(start_lin & 0x0FUL);
    }
    return EMS_OK;
}

/*============================================================================
 * fn 57h - move (exchange=0) / exchange (exchange=1)
 *============================================================================*/
unsigned char ems_move(const ems_move_t *m, int exchange)
{
    side_t        src, dst;
    unsigned int  snap[EMS_PHYS_PAGES];
    unsigned long remaining;
    unsigned char st, rst;
    int           overlap, reverse;
    int           pin_src = 0, pin_dst = 0;

    if (m->src_type > EMS_MEM_EXPANDED || m->dst_type > EMS_MEM_EXPANDED)
        return EMS_ERR_MEM_TYPE;
    if (m->length > 0x100000UL)    return EMS_ERR_LEN_TOO_LONG;

    /* Pin active expanded handles BEFORE validation & chunk loop so a nested
     * EMS dealloc + realloc between 512 B chunks cannot recycle the handle (N3). */
    if (m->src_type == EMS_MEM_EXPANDED) {
        st = ems_handle_pin(m->src_handle);
        if (st != EMS_OK) return st;
        pin_src = 1;
    }
    if (m->dst_type == EMS_MEM_EXPANDED &&
        (!pin_src || m->dst_handle != m->src_handle)) {
        st = ems_handle_pin(m->dst_handle);
        if (st != EMS_OK) {
            if (pin_src) ems_handle_unpin(m->src_handle);
            return st;
        }
        pin_dst = 1;
    }

    /* Validate both sides BEFORE length == 0 early exit (LIM 4.0 conformance). */
    st = validate_side(m->src_type, m->src_handle, m->src_offset, m->src_page_seg, m->length);
    if (st != EMS_OK) goto out_unpin;
    st = validate_side(m->dst_type, m->dst_handle, m->dst_offset, m->dst_page_seg, m->length);
    if (st != EMS_OK) goto out_unpin;
    if (m->length == 0UL) { st = EMS_OK; goto out_unpin; }

    /* Expanded operands require a valid non-zero EMS page frame! */
    if ((m->src_type == EMS_MEM_EXPANDED || m->dst_type == EMS_MEM_EXPANDED) &&
        ems_frame_segment() == 0u) {
        st = EMS_ERR_HARDWARE;
        goto out_unpin;
    }

    /* LIM 4.0 0x94: if one side is conventional and overlaps the EMS page frame
     * while the other is expanded, borrowing window 0/1 would bank-switch out
     * the conventional operand -> reject with EMS_ERR_CONV_EMS_OVL. */
    if (m->src_type != m->dst_type) {
        unsigned long frame_lin = (unsigned long)ems_frame_segment() * 16UL;
        unsigned long frame_end = frame_lin + (unsigned long)EMS_PHYS_PAGES * EMS_PAGE_SIZE;
        unsigned long cbase = (m->src_type == EMS_MEM_CONVENTIONAL)
            ? side_linear_base(EMS_MEM_CONVENTIONAL, m->src_page_seg, m->src_offset)
            : side_linear_base(EMS_MEM_CONVENTIONAL, m->dst_page_seg, m->dst_offset);
        if (cbase < frame_end && cbase + m->length > frame_lin) {
            st = EMS_ERR_CONV_EMS_OVL;
            goto out_unpin;
        }
    }

    overlap = regions_overlap(m, &reverse);
    if (overlap && exchange) { st = EMS_ERR_EXCH_OVERLAP; goto out_unpin; }   /* 97h */

#ifndef __WATCOMC__
    ems_phys_snapshot(snap);                 /* host: single-shot snapshot */
#endif
    st = EMS_OK;

    if (overlap && reverse) {
        /* LIM 4.0 fn 5700h: overlap with dst > src must copy high-to-low so
         * source bytes are preserved before overwrite, returning 0x92. */
        unsigned long sbase = side_linear_base(m->src_type, m->src_page_seg, m->src_offset);
        unsigned long dbase = side_linear_base(m->dst_type, m->dst_page_seg, m->dst_offset);
        remaining = m->length;
        while (remaining > 0) {
            unsigned int sseg, soff, dseg, doff, chunk;
            unsigned long room = remaining;
            unsigned int sr = rev_room(m->src_type, sbase + remaining);
            unsigned int dr = rev_room(m->dst_type, dbase + remaining);
#ifdef __WATCOMC__
            unsigned int flags;
            if (room > 512UL) room = 512UL;    /* keep per-chunk CLI latency tiny */
#endif
            if (room > sr) room = sr;
            if (room > dr) room = dr;
            chunk = (unsigned int)room;

#ifdef __WATCOMC__
            /* Snapshot + map + bounce + restore atomically per chunk under CLI
             * so a nested EMS dealloc/remap between chunks is NEVER overwritten
             * or resurrected by a stale pre-loop snapshot (HR2)! */
            flags = emv_irq_save_cli();
            ems_phys_snapshot(snap);
#endif
            st = map_rev_slice(m->src_type, m->src_handle, sbase + remaining - chunk,
                               0, &sseg, &soff);
            if (st == EMS_OK)
                st = map_rev_slice(m->dst_type, m->dst_handle, dbase + remaining - chunk,
                                   (unsigned char)((m->src_type == EMS_MEM_EXPANDED) ? 1 : 0),
                                   &dseg, &doff);
            if (st == EMS_OK)
                bounce_rev(dseg, doff, sseg, soff, chunk);
#ifdef __WATCOMC__
            rst = ems_phys_restore(snap);
            emv_irq_restore(flags);
            if (st == EMS_OK && rst != EMS_OK) st = rst;
#endif
            if (st != EMS_OK) break;
            remaining -= chunk;
        }
    } else {
        src.type = m->src_type; src.handle = m->src_handle;
        src.page = m->src_page_seg; src.off = m->src_offset;
        dst.type = m->dst_type; dst.handle = m->dst_handle;
        dst.page = m->dst_page_seg; dst.off = m->dst_offset;

        remaining = m->length;
        while (remaining > 0) {
            unsigned int sseg, soff, dseg, doff, chunk;
            unsigned long room = remaining;
#ifdef __WATCOMC__
            unsigned int flags;
            if (room > 512UL) room = 512UL;    /* keep per-chunk CLI latency tiny */
#endif
            if (room > side_room(&src)) room = side_room(&src);
            if (room > side_room(&dst)) room = side_room(&dst);
            chunk = (unsigned int)room;

#ifdef __WATCOMC__
            flags = emv_irq_save_cli();
            ems_phys_snapshot(snap);
#endif
            st = map_side(&src, 0, &sseg, &soff);
            if (st == EMS_OK)
                st = map_side(&dst, (unsigned char)((src.type == EMS_MEM_EXPANDED) ? 1 : 0),
                              &dseg, &doff);
            if (st == EMS_OK)
                bounce(dseg, doff, sseg, soff, chunk, exchange);
#ifdef __WATCOMC__
            rst = ems_phys_restore(snap);
            emv_irq_restore(flags);
            if (st == EMS_OK && rst != EMS_OK) st = rst;
#endif
            if (st != EMS_OK) break;

            side_advance(&src, chunk);
            side_advance(&dst, chunk);
            remaining -= chunk;
        }
    }

#ifdef __WATCOMC__
    rst = EMS_OK;                            /* every chunk restored its own live snap (HR2) */
#else
    rst = ems_phys_restore(snap);            /* restore the caller's mapping  */
#endif
    if (st  == EMS_OK && rst != EMS_OK) st = rst;
    if (st  == EMS_OK && overlap)       st = EMS_ERR_MOVE_OVERLAP;
out_unpin:
    if (pin_dst) ems_handle_unpin(m->dst_handle);
    if (pin_src) ems_handle_unpin(m->src_handle);
    return st;
}
