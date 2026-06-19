/*============================================================================
 * umafill.c - End-to-end UMB provisioning (DOS / on-hardware capstone)
 *
 * Detects a chipset, scans the UMA for safe (empty) blocks, claims each as a
 * UMB via mm_claim_umb (-> chipset shadow_set on NEAT), then VERIFIES the block
 * became writable RAM. On emulated NEAT (86Box) this exercises the whole stack:
 * ck286 detection -> umamap classifier -> mm seam -> neat_shadow_set registers.
 *
 * Build (DOS):  wmake umafill.exe
 *============================================================================*/

#include <stdio.h>
#include "umamap.h"
#include "mm_provider.h"

int main(void)
{
    uma_map_t     map;
    unsigned int  cand[UMA_BLOCKS];
    mm_provider_t chip;
    int           i, n, ok = 0;

    printf("umafill - scan UMA, shadow-fill candidates, verify\n");
    printf("--------------------------------------------------\n");

    if (mm_chipset_autodetect(&chip) != MM_OK) {
        printf("no recognized chipset; cannot create UMBs from motherboard.\n");
        return 1;
    }
    mm_register(&chip);
    printf("chipset : %s  (shadow caps: %s)\n", chip.name,
           (chip.caps & MM_CAP_UMB) ? "yes" : "no");

    uma_scan(&map, 0, 0);
    n = uma_umb_candidates(&map, cand, UMA_BLOCKS);
    printf("UMB candidates: %d\n", n);

    for (i = 0; i < n; i++) {
        mm_region_t r;
        r.seg = cand[i]; r.blocks = 1;
        if (mm_claim_umb(r) != MM_OK) {
            printf("  %04X: claim FAILED\n", cand[i]);
            continue;
        }
        if (uma_probe_writable(cand[i])) {
            printf("  %04X: shadow RW OK - now writable RAM (UMB)\n", cand[i]);
            ok++;
        } else {
            printf("  %04X: claimed, but not writable (no backing DRAM?)\n", cand[i]);
        }
    }

    printf("--------------------------------------------------\n");
    printf("%d/%d candidate blocks became usable UMBs\n", ok, n);
    return 0;
}
