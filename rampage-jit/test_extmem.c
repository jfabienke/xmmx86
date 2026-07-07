/*============================================================================
 * test_extmem.c - host test: extended-memory sizing + MM_PROV_EXTENDED
 *
 * Drives the host-simulated extended-memory size and verifies the provider it
 * publishes (base/size, caps, probe) and that the capability-based finder
 * locates it -- the path the XMS EMB allocator and the DMA reservation use.
 *
 * Build: cc -std=c89 -o t ext_mem.c mm_provider.c test_extmem.c
 *============================================================================*/

#include <stdio.h>
#include "ext_mem.h"
#include "mm_provider.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(const char *what, int cond)
{
    if (cond) { g_pass++; printf("  PASS  %s\n", what); }
    else      { g_fail++; printf("  FAIL  %s\n", what); }
}

int main(void)
{
    mm_provider_t prov;
    mm_provider_t *found;

    printf("=== extended-memory sizing + provider (host) ===\n\n");

    /* A typical 8 MB 286: 7 MB above the first 1 MB. */
    ext_sim_set_kb(7168UL);
    check("ext_mem_size_kb reports the sized value", ext_mem_size_kb() == 7168UL);
    check("ext_mem_base_kb == 1024 (1 MB line)",     ext_mem_base_kb() == 1024UL);

    check("autodetect builds a provider",            mm_extended_autodetect(&prov) == MM_OK);
    check("  class == MM_PROV_EXTENDED",             prov.klass == MM_PROV_EXTENDED);
    check("  caps include MM_CAP_EXTENDED",          (prov.caps & MM_CAP_EXTENDED) != 0);
    check("  probe() reports present",               prov.probe(&prov) == 1);
    check("  ext_base_kb == 1024",                   prov.ext_base_kb(&prov) == 1024UL);
    check("  ext_size_kb == 7168",                   prov.ext_size_kb(&prov) == 7168UL);
    check("  serves no UMA region",                  prov.region_count(&prov) == 0);

    check("register ok",                             mm_register(&prov) == MM_OK);
    found = mm_find_extended();
    check("mm_find_extended locates it",             found == &prov);

    /* No extended memory -> autodetect declines (diskless/1 MB machine). */
    ext_sim_set_kb(0UL);
    {
        mm_provider_t none;
        check("autodetect declines when 0 KB",       mm_extended_autodetect(&none) == MM_UNSUP);
    }

#ifdef DMA_NIC
    /* Layer 1 hole-honoring clamp (DMANIC): a raw-CMOS size that over-reports past
     * a 15-16 MB aperture is capped to the E801/88h hole-honoring extent, so the
     * XMS pool + XDMABUF carve never span the hole. Clamp only; never raises. */
    printf("\n[hole-honoring size clamp]\n");
    ext_sim_set_oracles(0UL, 0UL);
    check("no oracle -> reported passes through",    ext_hole_honoring_kb(15360UL) == 15360UL);
    ext_sim_set_oracles(14336UL, 0UL);               /* E801 says 14 MB: hole at 15-16 */
    check("E801 clamps an over-reported CMOS size",  ext_hole_honoring_kb(15360UL) == 14336UL);
    ext_sim_set_oracles(0UL, 14336UL);               /* 88h stopped at the hole */
    check("88h clamps too",                          ext_hole_honoring_kb(15360UL) == 14336UL);
    ext_sim_set_oracles(15360UL, 15360UL);           /* oracles agree: no hole */
    check("no hole -> size unchanged",               ext_hole_honoring_kb(15360UL) == 15360UL);
    ext_sim_set_oracles(20000UL, 0UL);               /* larger oracle must not raise */
    check("clamp never raises the size",             ext_hole_honoring_kb(15360UL) == 15360UL);
    ext_sim_set_oracles(14336UL, 12288UL);           /* two oracles: take the smaller */
    check("smaller of E801/88h wins",                ext_hole_honoring_kb(15360UL) == 12288UL);
#endif

    printf("\n--------------------------------------------\n");
    printf("ext-mem host tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
