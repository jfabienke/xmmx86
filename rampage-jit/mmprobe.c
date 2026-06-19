/*============================================================================
 * mmprobe.c - Report what the memory manager sees (DOS utility)
 *
 * Autodetects a 286 chipset, wraps it as a provider, and reports its
 * capabilities + the resolved A20 method. The manager's-eye view of the box.
 *
 * Build (DOS):  wmake mmprobe.exe
 *============================================================================*/

#include <stdio.h>
#include "mm_provider.h"

int main(void)
{
    mm_provider_t chip;

    printf("memory-manager chipset probe\n");
    printf("----------------------------\n");

    if (mm_chipset_autodetect(&chip) != MM_OK) {
        printf("No recognized 286 chipset on 0x22/0x23.\n");
        return 1;
    }

    printf("Provider : %s (chipset)\n", chip.name);
    printf("Caps     : UMB=%d SHADOW=%d NONCACHE=%d READBACK=%d\n",
           (chip.caps & MM_CAP_UMB)      ? 1 : 0,
           (chip.caps & MM_CAP_SHADOW)   ? 1 : 0,
           (chip.caps & MM_CAP_NONCACHE) ? 1 : 0,
           (chip.caps & MM_CAP_READBACK) ? 1 : 0);
    printf("Shadow   : %d region(s)\n", chip.region_count(&chip));
    printf("A20      : method=%s state=%d\n", mm_a20_name(), mm_a20_get());
    return 0;
}
