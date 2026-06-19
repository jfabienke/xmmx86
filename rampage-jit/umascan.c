/*============================================================================
 * umascan.c - UMA map report (DOS utility)
 *
 * Scans 0xA0000-0xFFFFF and prints the per-16K classification + the UMB
 * candidates the manager could safely fill. Manifest-lite.
 *
 * Build (DOS):  wmake umascan.exe
 *============================================================================*/

#include <stdio.h>
#include "umamap.h"

int main(void)
{
    uma_map_t    map;
    unsigned int cand[UMA_BLOCKS];
    int          i, n;

    printf("UMA map (A000-FFFF, 16K blocks)\n");
    printf("-------------------------------\n");

    uma_scan(&map, 0, 0);

    for (i = 0; i < UMA_BLOCKS; i++)
        printf("  %04X: %s\n", uma_block_seg(i), uma_class_name(map.cls[i]));

    n = uma_umb_candidates(&map, cand, UMA_BLOCKS);
    printf("\n%d UMB candidate block(s):", n);
    for (i = 0; i < n; i++) printf(" %04X", cand[i]);
    printf("\n");
    return 0;
}
