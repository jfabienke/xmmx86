/*============================================================================
 * ckdetect.c - Minimal 286 chipset detector (DOS utility)
 *
 * Probes the legacy 0x22/0x23 index/data ports and reports the detected
 * 286-era chipset, using the lifted ck286 module. Analogous to cache-kit's
 * CHIPSET.EXE, scoped to the 286 set.
 *
 * Build (DOS):  wmake ckdetect.exe
 *============================================================================*/

#include <stdio.h>
#include "ck_hal.h"

int main(void)
{
    const chipset_ops_t *cs = ck286_detect();

    printf("286 chipset detection (ports 0x22/0x23)\n");
    printf("---------------------------------------\n");

    if (cs == 0) {
        printf("No recognized 286 chipset.\n");
        return 1;
    }

    printf("Detected : %s\n", cs->name);
    printf("Vendor   : %s\n", cs->vendor);
    printf("Tier     : %s\n", cs->tier);
    printf("A20 gate : %s\n", (cs == &ops_ct_neat) ? "direct (RB12 0x6F GA20)" : "port 0x92");
    printf("Cache reg: %s\n", cs->cache_set == hal_stub_unsupported_i ? "none" : "yes");
    printf("Mode     : %s\n", cs->info_only ? "info-only" : "controllable");
    return 0;
}
