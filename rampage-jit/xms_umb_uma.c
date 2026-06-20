/*============================================================================
 * xms_umb_uma.c - reclaim UMA blocks as UMBs and seed the UMB allocator
 *
 * The hardware-discovery glue between the UMA scanner (umamap.c) / provider
 * seam (mm_claim_umb) and the UMB allocator (xms_umb.c). Kept separate so the
 * allocator stays pure and host-testable without the uma_scan/provider deps.
 * The resident driver (Phase 5) calls this after registering a UMB-capable
 * provider; validated on 86Box.
 *============================================================================*/

#include "xms.h"
#include "umamap.h"
#include "mm_provider.h"

unsigned int xms_umb_setup_from_uma(const unsigned int *excludes, int n_excludes)
{
    uma_map_t        map;
    unsigned int     cand[UMA_BLOCKS];
    xms_umb_region_t regions[UMA_BLOCKS];
    int              ncand, i, nreg = 0;
    unsigned int     total = 0;

    uma_scan(&map, excludes, n_excludes);
    ncand = uma_umb_candidates(&map, cand, UMA_BLOCKS);

    for (i = 0; i < ncand; i++) {
        mm_region_t r;
        r.seg    = cand[i];
        r.blocks = 1;                                  /* one 16 KB block */
        if (mm_claim_umb(r) == MM_OK) {                /* present it as RW RAM */
            regions[nreg].seg       = cand[i];
            regions[nreg].size_para = UMA_BLOCK_PARA;  /* 0x400 paragraphs */
            nreg++;
            total += UMA_BLOCK_PARA;
        }
    }
    xms_umb_init(regions, nreg);                        /* coalesces adjacent blocks */
    return total;
}
