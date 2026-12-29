/*============================================================================
 * xms_a20.c - XMS A20 line manager: reference-counted, method-abstracted
 *
 * Local enable/disable (fn 05h/06h) maintain a nesting count; global (03h/04h)
 * a separate flag. The physical A20 line is driven on iff (global||count>0).
 * Query (07h) tests the PHYSICAL line via the 1 MB address-wrap probe -- never
 * the reference count, which is the classic XMS conformance trap.
 *
 * Raw line control is pluggable (xms_a20_select): the 8042 keyboard controller
 * (universal), fast A20 (port 92h), or a chipset-direct method registered in
 * the mm_provider A20 registry (e.g. C&T NEAT). All three look identical to the
 * manager above them.
 *============================================================================*/

#include "xms.h"
#include "mm_provider.h"
#include "ck_hal.h"

#if defined(__WATCOMC__)
#include <dos.h>          /* MK_FP */
/* Preserve caller IF around the rare destructive A20 tie-breaker probe. */
static unsigned int a20_irq_save_cli(void);
#pragma aux a20_irq_save_cli =  \
    "pushf"                     \
    "pop    ax"                 \
    "cli"                       \
    value  [ax];
static void a20_irq_restore(unsigned int flags);
#pragma aux a20_irq_restore =   \
    "push   ax"                 \
    "popf"                      \
    parm   [ax];
#endif

/*--- selected raw method -----------------------------------------------------
 * Stored as an ID (a value), not a function pointer, so the A20 state survives
 * relocation of the engine into the HMA (#67) -- a copied function pointer would
 * dangle at the new base; a method ID does not. Dispatched by a20_raw_set/get. */
static int g_method = -1;   /* XMS_A20_FAST / _KBC / _CHIPSET; -1 = unselected */

/*--- reference state -------------------------------------------------------*/
static unsigned int g_local    = 0;   /* outstanding Local Enable count      */
static int          g_global   = 0;   /* Global Enable flag                  */
static unsigned int g_move_pin = 0;   /* internal Move A20 pin count (HR3)   */

/*--- chipset-registry shims (route through mm_a20_*) -----------------------*/
static int a20_chipset_set(int enable) { int r = mm_a20_set(enable); return (r == MM_UNSUP) ? HAL_ERR_UNSUP : HAL_OK; }
static int a20_chipset_get(void)       { int r = mm_a20_get();       return (r == MM_UNSUP) ? 0 : r; }

int xms_a20_select(int method)
{
    switch (method) {
    case XMS_A20_FAST:    g_method = XMS_A20_FAST;    break;
    case XMS_A20_KBC:     g_method = XMS_A20_KBC;     break;
    case XMS_A20_CHIPSET: g_method = XMS_A20_CHIPSET; break;
    case XMS_A20_AUTO:
    default:
        /* chipset/machine adapter registered one? else universal KBC fallback */
        g_method = (mm_a20_get() != MM_UNSUP) ? XMS_A20_CHIPSET : XMS_A20_KBC;
        break;
    }
    return 0;
}

/*--- dispatch the raw line by method ID (relative calls only -> relocatable) -*/
static int a20_raw_set(int on)
{
    switch (g_method) {
    case XMS_A20_FAST:    return generic_port92_a20_set(on);
    case XMS_A20_KBC:     return generic_kbc_a20_set(on);
    case XMS_A20_CHIPSET: return a20_chipset_set(on);
    default:              return HAL_ERR_UNSUP;
    }
}
#if !defined(__WATCOMC__)
static int a20_raw_get(void)    /* host a20_phys_test only; target probes the wrap */
{
    switch (g_method) {
    case XMS_A20_FAST:    return generic_port92_a20_get();
    case XMS_A20_KBC:     return generic_kbc_a20_get();
    case XMS_A20_CHIPSET: return a20_chipset_get();
    default:              return 0;
    }
}
#endif

#if defined(__WATCOMC__)
#pragma code_seg ("_ITEXT", "ITEXT")    /* copydown (#66): init-only */
#endif
void xms_a20_init(void)
{
    g_local    = 0;
    g_global   = 0;
    g_move_pin = 0;
    xms_a20_select(XMS_A20_AUTO);
}
#if defined(__WATCOMC__)
#pragma code_seg ("_TEXT", "CODE")
#endif

/*--- apply the desired line state ------------------------------------------*/
static int a20_desired(void) { return (g_global || g_local > 0 || g_move_pin > 0) ? 1 : 0; }

#if defined(__WATCOMC__)
extern int running_high(void);          /* ckhigh.asm: CS >= 0xF800 (HMA only; UMBs honor A20 disable) */
#endif

/* Forward declaration for target physical verification in a20_apply(). */
static int a20_phys_test(void);

static int a20_apply(int on)
{
    int rc;
#if defined(__WATCOMC__)
    unsigned int tries;
    if (!on && running_high()) return HAL_OK;
#endif
    if (g_method < 0) xms_a20_select(XMS_A20_AUTO);
    rc = a20_raw_set(on);
#if defined(__WATCOMC__)
    if (rc == HAL_OK) {
        for (tries = 0; tries < 256u; tries++) {
            if (a20_phys_test() == (on ? 1 : 0)) return HAL_OK;
        }
    }
    /* KBC timed out or did not flip physical A20 (8042-less / PS/2 / fast-A20):
     * try Port 0x92 fallback and switch g_method if it works. */
    if (g_method == XMS_A20_KBC) {
        if (generic_port92_a20_set(on) == HAL_OK) {
            for (tries = 0; tries < 64u; tries++) {
                if (a20_phys_test() == (on ? 1 : 0)) {
                    g_method = XMS_A20_FAST;
                    return HAL_OK;
                }
            }
        }
    }
    return HAL_ERR_UNSUP;
#else
    return rc;
#endif
}

/*--- physical line query: 1 MB address-wrap probe --------------------------
 * First compare 32 words (64 bytes) read-only between 0000:0000 and FFFF:0010.
 * If ANY word differs, A20 is guaranteed enabled with ZERO writes to the IVT or
 * live HMA (safe with DOS=HIGH). Only if all 64 bytes match identically do we
 * briefly invert 0000:0000 under CLI (never writing FFFF:0010 directly), check
 * whether FFFF:0010 mirrored it, and restore 0000:0000 + caller FLAGS. */
#if defined(__WATCOMC__)
static int a20_phys_test(void)
{
    unsigned int volatile __far *lo = (unsigned int volatile __far *) MK_FP(0x0000u, 0x0000u);
    unsigned int volatile __far *hi = (unsigned int volatile __far *) MK_FP(0xFFFFu, 0x0010u);
    unsigned int i, flags, save_lo;
    int enabled;

    for (i = 0; i < 32u; i++) {
        if (lo[i] != hi[i]) return 1;     /* distinct bytes => A20 enabled (read-only!) */
    }

    flags = a20_irq_save_cli();
    save_lo = lo[0];
    lo[0] = (unsigned int)(save_lo ^ 0xFFFFu);
    enabled = (hi[0] == lo[0]) ? 0 : 1;   /* mirrored => wrapped => A20 disabled */
    lo[0] = save_lo;
    a20_irq_restore(flags);
    return enabled;
}
#else
static int a20_phys_test(void)
{
    if (g_method < 0) xms_a20_select(XMS_A20_AUTO);
    return a20_raw_get();
}
#endif

/*--- XMS functions ---------------------------------------------------------*/
int xms_a20_global_enable(unsigned char *err)
{
    int prev = g_global;
    g_global = 1;
    if (a20_apply(1) != HAL_OK) {
        g_global = prev;                        /* roll back on HW failure */
        if (err) *err = XMS_ERR_A20;
        return 0;
    }
    if (err) *err = 0;
    return 1;
}

int xms_a20_global_disable(unsigned char *err)
{
    int prev = g_global;
    g_global = 0;
    if (a20_desired()) {                     /* locals or active Move pin keep A20 up: 0x94 (HR3) */
        if (err) *err = XMS_ERR_A20_STILL_ENABLED;
        return 0;
    }
    if (a20_apply(0) != HAL_OK) {
        g_global = prev;                     /* roll back on HW disable failure */
        if (err) *err = XMS_ERR_A20;
        return 0;
    }
    if (err) *err = 0;
    return 1;
}

int xms_a20_local_enable(unsigned char *err)
{
    if (g_local == 0xFFFFu) { if (err) *err = XMS_ERR_A20; return 0; }
    g_local++;
    if (a20_apply(a20_desired()) != HAL_OK) {
        g_local--;                              /* roll back refcount on HW failure! */
        if (err) *err = XMS_ERR_A20;
        return 0;
    }
    if (err) *err = 0;
    return 1;
}

int xms_a20_local_disable(unsigned char *err)
{
    unsigned int prev = g_local;
    if (g_local > 0) g_local--;
    if (a20_apply(a20_desired()) != HAL_OK) {
        g_local = prev;                         /* roll back refcount on HW failure! */
        if (err) *err = XMS_ERR_A20;
        return 0;
    }
    if (err) *err = 0;
    return 1;
}

/* Preserve physical A20 across internal Move/driver transfers (HR3): ALWAYS
 * hold g_move_pin so a nested IRQ doing Local Enable/Disable cannot turn A20
 * off mid-Move even when A20 started physically ON with both counters == 0! */
int xms_a20_move_enter(int *saved_phys, unsigned char *err)
{
    int phys, ok = 1;
#if defined(__WATCOMC__)
    unsigned int flags = a20_irq_save_cli();
#endif
    if (g_move_pin == 0xFFFFu) {
#if defined(__WATCOMC__)
        a20_irq_restore(flags);
#endif
        if (err) *err = XMS_ERR_A20;
        return 0;
    }
    phys = a20_phys_test();
    if (saved_phys) *saved_phys = phys;
    g_move_pin++;
    if (!phys) {
        if (a20_apply(1) != HAL_OK) {
            g_move_pin--;
            ok = 0;
            if (err) *err = XMS_ERR_A20;
        }
    }
    if (ok && err) *err = 0;
#if defined(__WATCOMC__)
    a20_irq_restore(flags);
#endif
    return ok;
}

int xms_a20_move_leave(int saved_phys, unsigned char *err)
{
    int ok = 1;
#if defined(__WATCOMC__)
    unsigned int flags = a20_irq_save_cli();
#endif
    if (g_move_pin > 0u) g_move_pin--;
    if (!saved_phys && !a20_desired()) {
        if (a20_apply(0) != HAL_OK) {
            /* Do NOT re-increment g_move_pin: this Move has finished and no
             * longer owns a pin; returning 0 reports the restore failure (HR3). */
            ok = 0;
            if (err) *err = XMS_ERR_A20;
        }
    }
    if (ok && err) *err = 0;
#if defined(__WATCOMC__)
    a20_irq_restore(flags);
#endif
    return ok;
}

int xms_a20_query(void) { return a20_phys_test(); }

#ifndef XMM_ENGINE
/*--- introspection (conformance harness) -----------------------------------*/
unsigned int xms_a20_local_count(void) { return g_local; }
int          xms_a20_global_state(void) { return g_global; }
void         xms_a20_reset(void) { g_local = 0; g_global = 0; g_move_pin = 0; }
#endif
