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
/* IF-preserving single write to a bank register: PUSHF / CLI / OUT DX,AL / POPF
 * -- the exact atomic, flags-preserving shell the JIT emitter wraps around its
 * OUT (board.c synth_*). The direct fast path uses this rather than a bare
 * outp() so it keeps the emitter's interrupt contract, not just its (port,value):
 * test_ems_board.c proves the byte-level (port,value) equivalence; this preserves
 * the flags/IF behavior the test cannot see. Verified to inline to
 * 9C FA EE 9D (no call) under Open Watcom. */
void ems_bank_out(unsigned int port, unsigned char val);
#pragma aux ems_bank_out =      \
    0x9C    /* pushf      */     \
    0xFA    /* cli        */     \
    0xEE    /* out dx, al */     \
    0x9D    /* popf       */     \
    parm [dx] [al] modify exact [];

static unsigned int ems_irq_save_cli(void);
#pragma aux ems_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void ems_irq_restore(unsigned int f);
#pragma aux ems_irq_restore = "push ax" "popf" parm [ax];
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
    int          unmap;
    size_t       n;

    if (g_bd == 0 || g_base_window < 0) return EMS_ERR_HARDWARE;

    unmap = (board_page == EMS_NIL);                      /* EMS_NIL => disable window */
    nw    = (unsigned int)g_base_window + window;         /* native board window       */

#if defined(__WATCOMC__)
    /* Fast path: the single-OUT families (consecutive w/o commit, high-offset)
     * program -- or disable -- the bank register with one IF-preserving OUT
     * (ems_bank_out = PUSHF/CLI/OUT/POPF), skipping the JIT emit + indirect call
     * on this hot path. bd_map_io / bd_unmap_io apply the emitter's exact bounds
     * + encoding (test_ems_board.c asserts they match the emitter). */
    {
        unsigned int port, val;
        int ok = unmap ? bd_unmap_io(g_bd, (unsigned char)nw, &port, &val)
                       : bd_map_io(g_bd, (unsigned char)nw, board_page, &port, &val);
        if (ok) {
            ems_bank_out(port, (unsigned char)val);
            return EMS_OK;
        }
    }
#endif

#if defined(__WATCOMC__)
    {
        /* Serialize static g_mapbuf[64] synthesis + execution under CLI so a
         * re-entrant ISR INT 67h cannot overwrite g_mapbuf mid-emission/call. */
        unsigned int flags = ems_irq_save_cli();
        n = unmap ? bd_synthesize_unmap(g_bd, g_mapbuf, (unsigned char)nw)
                  : bd_synthesize_map(g_bd, g_mapbuf, (unsigned char)nw, board_page);
        if (n == 0) {
            ems_irq_restore(flags);
            return EMS_ERR_PHYS_RANGE;
        }
        g_maplen = (unsigned int)n;
        ems_exec_primitive();
        ems_irq_restore(flags);
    }
#else
    n = unmap ? bd_synthesize_unmap(g_bd, g_mapbuf, (unsigned char)nw)
              : bd_synthesize_map(g_bd, g_mapbuf, (unsigned char)nw, board_page);
    if (n == 0) return EMS_ERR_PHYS_RANGE;                /* window/page off board */
    g_maplen = (unsigned int)n;

    ems_exec_primitive();
#endif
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
