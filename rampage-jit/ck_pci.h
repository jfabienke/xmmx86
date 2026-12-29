/*============================================================================
 * ck_pci.h - PCI-chipset shadow-RAM UMB provider (INIT-time, CHIP blob).
 *
 * The PCI-era analogue of the ISA chipset-UMB engine in ck_shadow.c: it makes
 * UMBs out of PCI host-bridge shadow RAM (C0000-EFFFF) with no EMM386, using
 * PCI BIOS (INT 1Ah) transport. Register facts (chipset PCI ID -> shadow
 * register/mask) are RE'd in docs/re/umbpci/umbpci-red.md and generated into
 * ck_pci_data.h. Detection returns the shared `ops_pci` chipset_ops_t so the
 * existing verify-gated chipset_umb_provision() -> uma_find pipeline consumes
 * it unchanged. Interop RE (EU SW Directive Art. 5-6).
 *
 * ops_pci is only wired into ck286_table[] when built with -dPCI_CHIP (the
 * PCI=1 build knob); this file is otherwise dormant.
 *============================================================================*/
#ifndef CK_PCI_H
#define CK_PCI_H

#include "ck_hal.h"

/* The chipset_ops entry (probe = PCI host-bridge match, shadow_set = PCI-BIOS
 * config RMW). Defined in ck_pci.c; referenced by ck286.c under PCI_CHIP. */
extern const chipset_ops_t ops_pci;

/* Number of contiguous 16 KB regions sharing any hardware shadow-enable bit
 * with `region` (1 = 16 KB, 2 = 32 KB, 4 = 64 KB, 12 = 192 KB Poulsbo). */
int pci_region_granularity(int region, int *first_region);

/* Nonzero if pci_probe() saw a present PCI host bridge that was explicitly
 * blacklisted/rejected -- ck286_detect() must NOT fall through to legacy
 * 0x22/0x24 probes on a rejected PCI machine! */
int pci_was_rejected(void);

/* Exact register snapshot/restore for transactional multi-region rollback. */
typedef struct {
    unsigned int  bdf;
    unsigned char reg;
    unsigned char val;
} pci_reg_snap_t;
#define PCI_GROUP_SNAP_MAX 24
int  pci_group_snapshot(int first_region, int count, pci_reg_snap_t *snap, int max_snap);
int  pci_group_restore(const pci_reg_snap_t *snap, int n);

/* Low-level PCI BIOS transport (target: INT 1Ah; host: simulated). Exposed for
 * unit tests. bdf = (bus << 8) | (dev << 3) | func, matching PCI BIOS BX. */
int           pci_present(void);
int           pci_find(unsigned int vendor, unsigned int device, unsigned int *bdf);
unsigned char pci_read8(unsigned int bdf, unsigned int reg);
void          pci_write8(unsigned int bdf, unsigned int reg, unsigned char val);

#if !defined(__WATCOMC__)
/*--- host-only PCI config-space simulation (for test_pci.c) ---*/
void          pcisim_reset(void);                 /* no PCI present, empty space   */
void          pcisim_add(unsigned int bdf, unsigned int vendor, unsigned int device);
unsigned char pcisim_get(unsigned int bdf, unsigned int reg);
void          pcisim_set(unsigned int bdf, unsigned int reg, unsigned char val);
/* Model a machine with NO PCI BIOS but a working config mechanism #1 (0xCF8/0xCFC):
 * forces the pci_* transport onto the mechanism-#1 fallback so it is unit-tested. */
void          pcisim_set_mech1(int on);
/* Model pre-386 CPUs (is386=0) to prove mechanism #1's .386 32-bit I/O is never run. */
void          pcisim_set_cpu(int is386);
/* Model PCI BIOS B102h transport errors (AH != 00h/86h) for HR7 testing. */
void          pcisim_set_find_err(int err);
#endif

#endif /* CK_PCI_H */
