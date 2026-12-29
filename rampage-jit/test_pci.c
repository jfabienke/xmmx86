/*============================================================================
 * test_pci.c - PCI-chipset shadow-RAM UMB provider (ck_pci.c) host goldens.
 *
 * Drives ops_pci against the host PCI config-space sim: detection (host-bridge
 * match, companion disambiguation, reject), and descriptor-apply correctness
 * (exact config-register writes) for the Intel PAM archetype, i810 packed reg,
 * VIA Apollo, and ALi Aladdin families -- the RE'd register maps in
 * docs/re/umbpci/umbpci-red.md. Ends with a full chipset_umb_provision()
 * integration run so the ck286_detect -> shadow_set path is exercised end-to-end.
 *============================================================================*/

#include <stdio.h>
#include "ck_hal.h"
#include "ck_pci.h"
#include "umamap.h"

extern unsigned int chipset_umb_provision(unsigned int excl_seg, unsigned int excl_para);
extern void cksim_reset(void);

static int g_pass, g_fail;
static void chk(const char *w, int c)
{
    printf("  [%s] %s\n", c ? "PASS" : "FAIL", w);
    if (c) g_pass++; else g_fail++;
}

/* region index helpers (0=C0000 .. 11=EC000) */
#define R_C0000 0
#define R_D0000 4
#define R_E0000 8

int main(void)
{
    printf("ck_pci - PCI-chipset shadow-RAM UMB provider\n");
    printf("--------------------------------------------\n");

    /* ---- no PCI present: probe must fail ---- */
    printf("[no PCI BIOS]\n");
    pcisim_reset();
    chk("probe() == 0 (no host bridge)", ops_pci.probe() == 0);

    /* ---- Intel 430FX (PAM archetype, needs PIIX companion) ---- */
    printf("[Intel 430FX: PAM 0x5A-0x5F + PIIX E-segment fixups]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x8086, 0x122D);       /* host bridge = 82437FX TSC */
    pcisim_add(0x0008, 0x8086, 0x122E);       /* companion   = 82371FB PIIX */
    chk("probe() matches 430FX", ops_pci.probe() == 1);
    chk("shadow_regions == 12", ops_pci.shadow_regions == 12);

    /* C0000 -> PAM1 (host reg 0x5A) low nibble set to 0x0F */
    ops_pci.shadow_set(R_C0000, SHADOW_RW);
    chk("C0000: host 0x5A low nibble = 0x0F", (pcisim_get(0x0000, 0x5A) & 0x0F) == 0x0F);
    chk("C0000: host 0x5A high nibble untouched", (pcisim_get(0x0000, 0x5A) & 0xF0) == 0x00);
    chk("shadow_get(C0000) == SHADOW_RW", ops_pci.shadow_get(R_C0000) == SHADOW_RW);

    /* E0000 -> PAM5 (0x5E) low nibble + PIIX 0x69 bit3 set + PIIX 0x4E bit6 cleared */
    pcisim_set(0x0008, 0x4E, 0xFF);           /* XBCS starts all-ones */
    ops_pci.shadow_set(R_E0000, SHADOW_RW);
    chk("E0000: host 0x5E low nibble = 0x0F", (pcisim_get(0x0000, 0x5E) & 0x0F) == 0x0F);
    chk("E0000: PIIX 0x69 bit3 set", (pcisim_get(0x0008, 0x69) & 0x08) == 0x08);
    chk("E0000: PIIX 0x4E bit6 cleared", (pcisim_get(0x0008, 0x4E) & 0x40) == 0x00);

    /* revert clears the PAM nibble again */
    ops_pci.shadow_set(R_C0000, SHADOW_DISABLED);
    chk("revert: host 0x5A low nibble cleared", (pcisim_get(0x0000, 0x5A) & 0x0F) == 0x00);

    /* ---- Intel 810 (single packed reg 0x51, 64K granular, no companion) ---- */
    printf("[Intel 810: packed reg 0x51]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x8086, 0x7120);
    chk("probe() matches 810", ops_pci.probe() == 1);
    ops_pci.shadow_set(R_C0000, SHADOW_RW);   /* C-super-region: 0x51 bits 1:0 */
    ops_pci.shadow_set(R_D0000, SHADOW_RW);   /* D-super-region: 0x51 bits 3:2 */
    ops_pci.shadow_set(R_E0000, SHADOW_RW);   /* E-super-region: 0x51 bits 5:4 */
    chk("810: reg 0x51 == 0x3F (C|D|E enabled)", pcisim_get(0x0000, 0x51) == 0x3F);

    /* ---- VIA Apollo VP3 (0x61-0x63 + companion 0x4E aux + 0x52 clear) ---- */
    printf("[VIA Apollo VP3: 0x61 shadow + 0x4E aux + 0x52 clear]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x1106, 0x0597);
    pcisim_add(0x0038, 0x1106, 0x0586);       /* VT82C586 ISA bridge (companion) */
    pcisim_set(0x0000, 0x52, 0xFF);           /* 0x52 starts all-ones */
    chk("probe() matches Apollo VP3", ops_pci.probe() == 1);
    ops_pci.shadow_set(R_C0000, SHADOW_RW);
    chk("VIA C0000: host 0x61 bits1:0 set", (pcisim_get(0x0000, 0x61) & 0x03) == 0x03);
    chk("VIA C0000: companion 0x4E bit0 set", (pcisim_get(0x0038, 0x4E) & 0x01) == 0x01);
    chk("VIA C0000: host 0x52 bit7 cleared", (pcisim_get(0x0000, 0x52) & 0x80) == 0x00);

    /* ---- ALi Aladdin V M1541 (0x56 read + 0x58 write + 0x5A clear) ---- */
    printf("[ALi Aladdin V: 0x56 read-en + 0x58 write-en + 0x5A attr-clear]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x10B9, 0x1541);
    pcisim_set(0x0000, 0x5A, 0xFF);
    chk("probe() matches Aladdin V", ops_pci.probe() == 1);
    ops_pci.shadow_set(R_C0000, SHADOW_RW);
    chk("ALi C0000: 0x56 bit0 (read) set", (pcisim_get(0x0000, 0x56) & 0x01) == 0x01);
    chk("ALi C0000: 0x58 bit0 (write) set", (pcisim_get(0x0000, 0x58) & 0x01) == 0x01);
    chk("ALi C0000: 0x5A bit0 (attr) cleared", (pcisim_get(0x0000, 0x5A) & 0x01) == 0x00);

    /* ---- reject: recognised chipset with no shadow (flag10 >= 2) ---- */
    printf("[reject: ATI host bridge -> no shadow]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x1002, 0xCBB2);       /* ATI RS200, desc = REJECT, flag10 = 2 */
    chk("probe() == 0 (reject)", ops_pci.probe() == 0);

    /* ---- disambiguation miss: 430FX ID but PIIX absent -> no match ---- */
    printf("[disambiguation: 430FX host bridge without PIIX]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x8086, 0x122D);       /* host bridge present, companion missing */
    chk("probe() == 0 (companion absent)", ops_pci.probe() == 0);

    /* ---- full integration: chipset_umb_provision over the ck286 detect path ---- */
    printf("[integration: chipset_umb_provision on 430FX]\n");
    umasim_reset();                            /* all UMA blocks empty */
    cksim_reset();                             /* no ISA chipset -> ISA probes miss */
    pcisim_reset();
    pcisim_add(0x0000, 0x8086, 0x122D);
    pcisim_add(0x0008, 0x8086, 0x122E);
    {
        unsigned int n = chipset_umb_provision(0, 0);
        chk("provisioned > 0 blocks", n > 0);
        chk("C0000 PAM enabled after provision", (pcisim_get(0x0000, 0x5A) & 0x0F) == 0x0F);
    }

    /* ---- mechanism #1 fallback: no PCI BIOS, direct 0xCF8/0xCFC transport ---- */
    printf("[mechanism #1 fallback: no BIOS, direct 0xCF8/0xCFC]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x8086, 0x122D);       /* 430FX host bridge */
    pcisim_add(0x0008, 0x8086, 0x122E);       /* PIIX companion (dev 1) */
    pcisim_set_mech1(1);                       /* BIOS absent; mechanism #1 works */
    chk("pci_present() selects mechanism #1", pci_present() == 1);
    /* byte-lane round trip through 0xCF8/0xCFC: reg 0x5F -> lane 3 (top byte) */
    pci_write8(0x0000, 0x5F, 0xA5);
    chk("mech1 read8 sees mech1 write8 (reg&3==3)", pci_read8(0x0000, 0x5F) == 0xA5);
    chk("mech1 write8 landed in config space", pcisim_get(0x0000, 0x5F) == 0xA5);
    {   /* bus-0 scan (m1_find) locates the companion at a non-zero device */
        unsigned int cbdf = 0xFFFF;
        chk("m1_find locates PIIX companion", pci_find(0x8086, 0x122E, &cbdf) && cbdf == 0x0008);
    }
    /* probe + descriptor apply must behave identically over the fallback transport */
    chk("probe() matches 430FX via mechanism #1", ops_pci.probe() == 1);
    pcisim_set(0x0008, 0x4E, 0xFF);            /* XBCS all-ones */
    ops_pci.shadow_set(R_C0000, SHADOW_RW);    /* host-bridge write (reg 0x5A, lane 2) */
    ops_pci.shadow_set(R_E0000, SHADOW_RW);    /* companion write (dev 1) via mechanism #1 */
    chk("C0000 PAM enabled via mechanism #1", (pcisim_get(0x0000, 0x5A) & 0x0F) == 0x0F);
    chk("E0000 PIIX 0x69 bit3 set via mechanism #1", (pcisim_get(0x0008, 0x69) & 0x08) == 0x08);

    /* ---- pre-386 CPU guard: NEVER execute .386 0xCF8 I/O on 8086/286 ---- */
    printf("[pre-386 CPU guard: mechanism #1 refused on 8086/286]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x8086, 0x122D);
    pcisim_set_mech1(1);
    pcisim_set_cpu(0);                         /* 8086 / 286 */
    chk("pci_present() == 0 on pre-386 without PCI BIOS", pci_present() == 0);
    chk("ops_pci.probe() == 0 on pre-386", ops_pci.probe() == 0);

    /* ---- disambiguated blacklist: VIA 1106:3091 + 0686 MUST reject, not fall through ---- */
    printf("[blacklist: VIA 1106:3091 + 0686 rejected]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x1106, 0x3091);
    pcisim_add(0x0038, 0x1106, 0x0686);
    chk("VIA 3091 + 0686 blacklisted -> probe() == 0", ops_pci.probe() == 0);
    chk("pci_was_rejected() == 1", pci_was_rejected() == 1);

    /* ---- HR7: BIOS transport error on VIA 3091 companion lookup MUST reject ---- */
    printf("[HR7: BIOS B102h transport error aborts instead of falling through]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x1106, 0x3091);
    pcisim_set_find_err(1);
    chk("VIA 3091 + B102h error -> probe() == 0", ops_pci.probe() == 0);
    chk("VIA 3091 + B102h error -> pci_was_rejected() == 1", pci_was_rejected() == 1);

    /* ---- MR6: companion shared bits included in pci_region_granularity ---- */
    printf("[MR6: Intel 430FX E-segment companion bits form 64 KB group]\n");
    pcisim_reset();
    pcisim_add(0x0000, 0x8086, 0x122D);
    pcisim_add(0x0008, 0x8086, 0x122E);
    chk("probe() matches 430FX", ops_pci.probe() == 1);
    {
        int first = -1;
        int cnt = pci_region_granularity(R_E0000, &first);
        chk("430FX E0000 granularity == 4 (64 KB shared PIIX 0x4E/0x69)", cnt == 4 && first == 8);
    }

    printf("--------------------------------------------\n");
    printf("ck_pci: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
