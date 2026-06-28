/*============================================================================
 * ems_board.c - EMS manager backend over the board JIT (tier-0 / 8088)
 *
 * Realises ems_map_fn for a hardware bank-switched RAM board: translate the
 * (logical-resolved board page, physical window) the manager hands us into a
 * native board window, ask the descriptor-driven JIT (bd_synthesize_map) for the
 * board's exact bank-switch primitive, and run it. The JIT is the SAME emitter
 * family byte-verified against REMM.SYS / the published board sources, so there
 * is no second copy of any board's register protocol to keep in sync.
 *
 * The window translation and the emitter selection are pure C (host-testable:
 * the host build records the last emitted primitive for byte-comparison against
 * the golden vector). Only executing the emitted primitive is target-specific.
 * See docs/EMS_DESIGN.md and test_ems_board.c.
 *============================================================================*/

#include "ems.h"
#include "ems_board.h"
#include "board.h"   /* board_descriptor_t, bd_synthesize_map (pulls in rampage.h) */

#if defined(__WATCOMC__)
#include <conio.h>   /* outp() for the single-OUT fast path */
#endif

/*--- bound board ----------------------------------------------------------*/
static const board_descriptor_t *g_bd;        /* selected board descriptor    */
static int           g_base_window;            /* native window of EMS window 0 */
static unsigned char g_mapbuf[64];             /* one emitted map primitive     */
static unsigned int  g_maplen;                 /* its length                    */

/*============================================================================
 * execute the emitted bank-switch primitive
 *
 * The block is self-contained, IF-preserving (PUSHF/CLI..POPF), and ends in a
 * near RET; in small model CS==DS so g_mapbuf is reachable by a near indirect
 * call (rampage.h: "must be invoked by a NEAR CALL from the same code segment").
 * On the host we never execute board code -- the primitive bytes are inspected
 * directly via ems_board_last().
 *============================================================================*/
#if defined(__WATCOMC__)
static void ems_exec_primitive(void)
{
    void (*prim)(void);
    prim = (void (*)(void))(void *)g_mapbuf;
    prim();
}
#else
static void ems_exec_primitive(void)
{
    /* host: no execution; g_mapbuf/g_maplen are inspected by the harness */
}

const unsigned char *ems_board_last(unsigned int *len)
{
    if (len) *len = g_maplen;
    return g_mapbuf;
}
#endif

/*============================================================================
 * ems_map_fn: map board_page into physical window (0..EMS_PHYS_PAGES-1)
 *============================================================================*/
static unsigned char ems_board_map(unsigned int board_page, unsigned char window)
{
    unsigned int nw;
    size_t       n;

    if (g_bd == 0 || g_base_window < 0) return EMS_ERR_HARDWARE;

    nw = (unsigned int)g_base_window + window;            /* native board window */

#if defined(__WATCOMC__)
    /* Fast path: the single-OUT families (consecutive w/o commit, high-offset)
     * are one `OUT DX, AL`; program the bank register directly and skip the JIT
     * emit + indirect call on this hot map path. bd_map_io applies the same
     * bounds + encoding as the emitter (test_ems_board.c asserts they match). */
    {
        unsigned int port, val;
        if (bd_map_io(g_bd, (unsigned char)nw, board_page, &port, &val)) {
            outp(port, (unsigned char)val);
            return EMS_OK;
        }
    }
#endif

    n = bd_synthesize_map(g_bd, g_mapbuf, (unsigned char)nw, board_page);
    if (n == 0) return EMS_ERR_PHYS_RANGE;                /* window/page off board */
    g_maplen = (unsigned int)n;

    ems_exec_primitive();
    return EMS_OK;
}

/*============================================================================
 * bind backend to a board + frame, cap page count, register with the manager
 *============================================================================*/
void ems_board_install(const board_descriptor_t *bd, unsigned int frame_seg,
                       unsigned int total_pages)
{
    unsigned int cap;

    g_bd          = bd;
    g_base_window = (bd != 0) ? bd_window_for_seg(bd, frame_seg) : -1;

    if (bd == 0 || g_base_window < 0) {
        ems_backend_set(0, 0u, 0u);          /* no board -> EMS unavailable */
        return;
    }

    cap = bd->max_page + 1u;                  /* board page ceiling */
    if (total_pages > cap)            total_pages = cap;
    if (total_pages > EMS_MAX_PAGES)  total_pages = EMS_MAX_PAGES;

    ems_backend_set(ems_board_map, total_pages, frame_seg);
}
