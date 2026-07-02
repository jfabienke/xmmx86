/*============================================================================
 * mm_plan.h - INIT-time memory-config arbitration across detected providers
 *
 * The "decide the best configuration of each" layer (user directive 2026-07-02):
 * after the stub detects the motherboard chipset (mm_chipset_autodetect) AND any
 * RAM/EMS boards (mm_from_board) and registers them, mm_arbitrate() reads their
 * capability flags and picks who serves what:
 *   - EMS       : a bank-switch board (MM_CAP_BANKSWITCH) at its page frame;
 *   - UMBs      : a shadow-RAM chipset (MM_CAP_SHADOW) preferred -- free, uses no
 *                 board pages -- else a UMB-capable board (board-backed UMA);
 *   - XMS extent: a linear extended board (MM_CAP_EXTENDED), the #79 slow tier.
 * Providers compose by region-EXCLUSION: the EMS board's frame is reserved so the
 * chipset UMB provisioner (xms_umb_setup_from_uma) never shadows over a live frame.
 * Pure policy over the mm_provider registry -- no hardware I/O, host-testable.
 *============================================================================*/
#ifndef MM_PLAN_H
#define MM_PLAN_H

#include "mm_provider.h"

#define MM_PLAN_MAX_EXCL   24     /* one per UMA 16 KB block (0xA0000-0xFFFFF) */

typedef struct {
    mm_provider_t *ems;                    /* serves EMS (bank-switch board), or 0 */
    mm_provider_t *umb;                    /* serves UMBs (chipset shadow pref), or 0 */
    mm_provider_t *extent;                 /* supplies XMS extended extent, or 0    */
    unsigned int   excl[MM_PLAN_MAX_EXCL]; /* UMA segs reserved from UMB shadowing  */
    int            n_excl;
} mm_plan_t;

/* Arbitrate the best configuration from the currently-registered providers.
 * Fills *out; always returns MM_OK (an all-zero plan means nothing was detected). */
int mm_arbitrate(mm_plan_t *out);

#endif /* MM_PLAN_H */
