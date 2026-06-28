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
#pragma code_seg ( "EMS40_TEXT", "CODE40" )

/*--- a running operand cursor ----------------------------------------------*/
typedef struct {
    unsigned char type;    /* EMS_MEM_CONVENTIONAL | EMS_MEM_EXPANDED       */
    unsigned int  handle;  /* EMS handle (expanded only)                    */
    unsigned int  page;    /* EMS: logical page | conv: segment             */
    unsigned int  off;     /* EMS: offset within page (<PAGE) | conv: offset */
} side_t;

/*--- do two [a,a+len) and [b,b+len) byte ranges intersect? -----------------*/
static int ranges_intersect(unsigned long a, unsigned long b, unsigned long len)
{
    unsigned long ae = a + len, be = b + len;
    return (a < be && b < ae);
}

/*--- would the two operands touch the same bytes? --------------------------*/
static int regions_overlap(const ems_move_t *m)
{
    if (m->src_type != m->dst_type) return 0;          /* conv vs ems: disjoint */
    if (m->src_type == EMS_MEM_EXPANDED) {
        if (m->src_handle != m->dst_handle) return 0;
        return ranges_intersect(
            (unsigned long)m->src_page_seg * EMS_PAGE_SIZE + m->src_offset,
            (unsigned long)m->dst_page_seg * EMS_PAGE_SIZE + m->dst_offset,
            m->length);
    }
    return ranges_intersect(
        (unsigned long)m->src_page_seg * 16u + m->src_offset,
        (unsigned long)m->dst_page_seg * 16u + m->dst_offset,
        m->length);
}

/*--- validate one operand against its handle's allocation -------------------*/
static unsigned char validate_side(unsigned char type, unsigned int handle,
                                   unsigned int off, unsigned int page,
                                   unsigned long length)
{
    unsigned int  count;
    unsigned long endpage;

    if (type == EMS_MEM_CONVENTIONAL) return EMS_OK;   /* seg:off, unconstrained */

    if (ems_handle_pages(handle, &count) != EMS_OK) return EMS_ERR_INVALID_HANDLE;
    if (off >= EMS_PAGE_SIZE)                        return EMS_ERR_OFFSET_RANGE;
    if (page >= count)                               return EMS_ERR_LEN_EXCEEDS;
    endpage = (unsigned long)page + (off + length - 1) / EMS_PAGE_SIZE;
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

/*============================================================================
 * fn 57h - move (exchange=0) / exchange (exchange=1)
 *============================================================================*/
unsigned char ems_move(const ems_move_t *m, int exchange)
{
    side_t        src, dst;
    unsigned int  snap[EMS_PHYS_PAGES];
    unsigned long remaining;
    unsigned char st, rst;
    int           overlap;

    if (m->src_type > EMS_MEM_EXPANDED || m->dst_type > EMS_MEM_EXPANDED)
        return EMS_ERR_MEM_TYPE;
    if (m->length == 0)            return EMS_OK;
    if (m->length > 0x100000UL)    return EMS_ERR_LEN_TOO_LONG;

    st = validate_side(m->src_type, m->src_handle, m->src_offset, m->src_page_seg, m->length);
    if (st != EMS_OK) return st;
    st = validate_side(m->dst_type, m->dst_handle, m->dst_offset, m->dst_page_seg, m->length);
    if (st != EMS_OK) return st;

    overlap = regions_overlap(m);
    if (overlap && exchange) return EMS_ERR_EXCH_OVERLAP;   /* 97h */

    src.type = m->src_type; src.handle = m->src_handle;
    src.page = m->src_page_seg; src.off = m->src_offset;
    dst.type = m->dst_type; dst.handle = m->dst_handle;
    dst.page = m->dst_page_seg; dst.off = m->dst_offset;

    ems_phys_snapshot(snap);                 /* preserve the caller's mapping */
    st = EMS_OK;

    remaining = m->length;
    while (remaining > 0) {
        unsigned int sseg, soff, dseg, doff, chunk;
        unsigned long room = remaining;
        if (room > side_room(&src)) room = side_room(&src);
        if (room > side_room(&dst)) room = side_room(&dst);
        chunk = (unsigned int)room;

        st = map_side(&src, 0, &sseg, &soff);
        if (st != EMS_OK) break;
        st = map_side(&dst, (unsigned char)((src.type == EMS_MEM_EXPANDED) ? 1 : 0),
                      &dseg, &doff);
        if (st != EMS_OK) break;

        bounce(dseg, doff, sseg, soff, chunk, exchange);

        side_advance(&src, chunk);
        side_advance(&dst, chunk);
        remaining -= chunk;
    }

    rst = ems_phys_restore(snap);            /* restore the caller's mapping  */
    if (st  != EMS_OK) return st;
    if (rst != EMS_OK) return rst;
    return overlap ? EMS_ERR_MOVE_OVERLAP : EMS_OK;
}
