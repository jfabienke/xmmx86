/*============================================================================
 * mm_plan.c - arbitrate the best memory configuration across detected providers
 *
 * See mm_plan.h. The policy, in one place so it is auditable:
 *   EMS    -> the first bank-switch board (MM_CAP_BANKSWITCH): only a board can
 *             bank-switch a page frame, so it owns EMS and its frame is reserved.
 *   UMB    -> a shadow-RAM chipset (MM_CAP_SHADOW) is PREFERRED: it manufactures
 *             UMBs from empty UMA in real mode without consuming any board page.
 *             If no such chipset, fall back to a UMB-capable board (board-backed
 *             UMA, #73) so a board-only machine still gets UMBs.
 *   extent -> a linear extended board (MM_CAP_EXTENDED) supplies the #79 XMS slow
 *             tier; independent of the UMA, so it never conflicts.
 * Composition is by region-exclusion: the EMS board's frame block(s) are added to
 * excl[], which the caller hands to xms_umb_setup_from_uma() so the chipset UMB
 * pass skips them -- no UMA block is ever claimed by two providers.
 *============================================================================*/

#include "mm_plan.h"

int mm_arbitrate(mm_plan_t *out)
{
    int i, np;

    out->ems = out->umb = out->extent = 0;
    out->n_excl = 0;
    np = mm_provider_count();

    /* Pass 1: assign roles by capability. A shadow chipset overrides any earlier
     * board choice for UMB (chipset UMBs are free); the first bank-switch board
     * takes EMS; the first linear board takes the extended extent. */
    for (i = 0; i < np; i++) {
        mm_provider_t *p = mm_provider_at(i);
        if (p == 0) continue;
        if (!out->ems    && (p->caps & MM_CAP_BANKSWITCH)) out->ems    = p;
        if (!out->extent && (p->caps & MM_CAP_EXTENDED))   out->extent = p;
        if (p->caps & MM_CAP_SHADOW)                       out->umb    = p; /* chipset preferred */
    }

    /* Pass 2: UMB fallback -- no shadow chipset, so a UMB-capable board (the
     * board-backed-UMA path) provisions UMBs instead. */
    if (out->umb == 0) {
        for (i = 0; i < np; i++) {
            mm_provider_t *p = mm_provider_at(i);
            if (p != 0 && (p->caps & MM_CAP_UMB)) { out->umb = p; break; }
        }
    }

    /* Reserve the EMS board's live frame region(s) from the UMB shadow pass.
     * Only needed when a DIFFERENT provider serves UMBs (a shadow chipset); if the
     * EMS board is itself the UMB source, its own provisioner already avoids the
     * frame, and reserving would wastefully forbid the whole board. */
    if (out->ems != 0 && out->umb != 0 && out->umb != out->ems) {
        int n = out->ems->region_count(out->ems), j;
        for (j = 0; j < n; j++) {
            mm_region_t r;
            int         mode;
            unsigned int b;
            if (out->ems->region_get(out->ems, j, &r, &mode) != MM_OK) continue;
            for (b = 0; b < (unsigned int)r.blocks && out->n_excl < MM_PLAN_MAX_EXCL; b++)
                out->excl[out->n_excl++] = r.seg + b * 0x400u;   /* 16 KB = 0x400 paras */
        }
    }

    return MM_OK;
}
