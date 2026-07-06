/*============================================================================
 * ck_pci.c - PCI-chipset shadow-RAM UMB provider (INIT-time, reclaimable).
 *
 * Lifts the UMBPCI technique (docs/re/umbpci/umbpci-red.md) into XMMx86: create
 * UMBs from PCI host-bridge shadow RAM without EMM386. Transport is PCI BIOS
 * (INT 1Ah, all 16-bit byte calls); detection matches the host bridge (bus0/
 * dev0) against the generated chipset table (ck_pci_data.h) with the companion-
 * device disambiguation; shadow-enable is a descriptor-driven per-16K config
 * read-modify-write, exactly the apply routine RE'd at UMBPCI +0x4A02:
 *     new = (old & ~and_mask) | (or_mask & and_mask)
 * dev_flag selects host bridge (0) vs companion/ISA-bridge (1).
 *
 * Detection returns `ops_pci`; chipset_umb_provision() then shadow-enables each
 * empty UMA block and the low stub's uma_find independently write/read-back
 * VERIFIES before claiming -- so an unmodelled or wrong chipset write can never
 * publish a non-writable block. Interop RE (EU SW Directive Art. 5-6).
 *
 * NOTE: flag8 (mark the new UMBs Write-Back cacheable via fixed MTRRs) is a P6+
 * performance optimisation and is deliberately NOT implemented here -- the UMBs
 * are correct but uncached. See the RE record's flag8 section for the recipe.
 *============================================================================*/

#include "ck_hal.h"
#include "ck_pci.h"
#include "ck_pci_data.h"

/*--------------------------------------------------------------------------
 * PCI BIOS transport
 *------------------------------------------------------------------------*/
#if defined(__WATCOMC__)
#include <i86.h>

/* PCI BIOS present: INT 1Ah AX=B101 -> EDX='PCI ' (DX low word = 0x4350). */
int pci_present(void)
{
    union REGS r;
    r.w.ax = 0xB101;
    int86(0x1A, &r, &r);
    return (!r.w.cflag && r.h.ah == 0 && r.w.dx == 0x4350);
}

/* Find PCI device: INT 1Ah AX=B102, CX=device, DX=vendor, SI=index -> BX=bdf. */
int pci_find(unsigned int vendor, unsigned int device, unsigned int *bdf)
{
    union REGS r;
    r.w.ax = 0xB102;
    r.w.cx = device;
    r.w.dx = vendor;
    r.w.si = 0;
    int86(0x1A, &r, &r);
    if (r.w.cflag || r.h.ah) return 0;
    *bdf = r.w.bx;
    return 1;
}

/* Read config byte: INT 1Ah AX=B108, BX=bdf, DI=reg -> CL. */
unsigned char pci_read8(unsigned int bdf, unsigned int reg)
{
    union REGS r;
    r.w.ax = 0xB108;
    r.w.bx = bdf;
    r.w.di = reg;
    int86(0x1A, &r, &r);
    return r.h.cl;
}

/* Write config byte: INT 1Ah AX=B10B, BX=bdf, DI=reg, CL=val. */
void pci_write8(unsigned int bdf, unsigned int reg, unsigned char val)
{
    union REGS r;
    r.w.ax = 0xB10B;
    r.w.bx = bdf;
    r.w.di = reg;
    r.h.cl = val;
    int86(0x1A, &r, &r);
}

#else /* ---- host PCI config-space simulation ---- */

#define PCISIM_MAX 8
static struct { unsigned int bdf; unsigned char cfg[256]; int used; } sim_dev[PCISIM_MAX];
static int sim_present;

void pcisim_reset(void)
{
    int i;
    sim_present = 0;
    for (i = 0; i < PCISIM_MAX; i++) sim_dev[i].used = 0;
}

static int sim_slot(unsigned int bdf)
{
    int i;
    for (i = 0; i < PCISIM_MAX; i++)
        if (sim_dev[i].used && sim_dev[i].bdf == bdf) return i;
    return -1;
}

void pcisim_add(unsigned int bdf, unsigned int vendor, unsigned int device)
{
    int i, s = sim_slot(bdf);
    if (s < 0) {
        for (i = 0; i < PCISIM_MAX; i++) if (!sim_dev[i].used) { s = i; break; }
        if (s < 0) return;
        for (i = 0; i < 256; i++) sim_dev[s].cfg[i] = 0;
        sim_dev[s].bdf = bdf;
        sim_dev[s].used = 1;
    }
    sim_dev[s].cfg[0] = (unsigned char)(vendor & 0xFF);
    sim_dev[s].cfg[1] = (unsigned char)(vendor >> 8);
    sim_dev[s].cfg[2] = (unsigned char)(device & 0xFF);
    sim_dev[s].cfg[3] = (unsigned char)(device >> 8);
    sim_present = 1;
}

unsigned char pcisim_get(unsigned int bdf, unsigned int reg)
{
    int s = sim_slot(bdf);
    return (s >= 0) ? sim_dev[s].cfg[reg & 0xFF] : 0xFF;
}

void pcisim_set(unsigned int bdf, unsigned int reg, unsigned char val)
{
    int s = sim_slot(bdf);
    if (s >= 0) sim_dev[s].cfg[reg & 0xFF] = val;
}

int pci_present(void) { return sim_present; }

int pci_find(unsigned int vendor, unsigned int device, unsigned int *bdf)
{
    int i;
    for (i = 0; i < PCISIM_MAX; i++) {
        if (!sim_dev[i].used) continue;
        if ((sim_dev[i].cfg[0] | (sim_dev[i].cfg[1] << 8)) != (int)vendor) continue;
        if ((sim_dev[i].cfg[2] | (sim_dev[i].cfg[3] << 8)) != (int)device) continue;
        *bdf = sim_dev[i].bdf;
        return 1;
    }
    return 0;
}

unsigned char pci_read8(unsigned int bdf, unsigned int reg) { return pcisim_get(bdf, reg); }
void pci_write8(unsigned int bdf, unsigned int reg, unsigned char val) { pcisim_set(bdf, reg, val); }

#endif /* transport */

/*--------------------------------------------------------------------------
 * Detection + descriptor apply (shared target/host)
 *------------------------------------------------------------------------*/
#define PCI_HOSTBRIDGE_BDF 0x0000u          /* bus0 / dev0 / func0 */
#define PCI_C0000_SEGHI    0xC0             /* region 0 base >> 8   */

static const pci_desc_t *cur_desc;          /* matched chipset descriptor */
static unsigned int      cur_host_bdf;
static unsigned int      cur_comp_bdf;      /* companion (ISA bridge) for dev_flag=1 */

/* Probe: PCI present -> read host bridge -> match table (+ companion). */
static int pci_probe(void)
{
    unsigned int ven, dev, comp;
    int i;

    cur_desc = 0;
    if (!pci_present()) return 0;

    ven = pci_read8(PCI_HOSTBRIDGE_BDF, 0) | (pci_read8(PCI_HOSTBRIDGE_BDF, 1) << 8);
    dev = pci_read8(PCI_HOSTBRIDGE_BDF, 2) | (pci_read8(PCI_HOSTBRIDGE_BDF, 3) << 8);

    for (i = 0; i < PCI_N_CHIPS; i++) {
        if (pci_chip[i].vendor != ven || pci_chip[i].device != dev) continue;
        if (pci_chip[i].desc == PCI_DESC_REJECT) continue;      /* recognised, no shadow */
        if (pci_chip[i].flag10 > 1) continue;                   /* 2-6 = refuse           */
        if (pci_chip[i].disambig) {                             /* needs companion device */
            if (!pci_find(ven, pci_chip[i].disambig, &comp)) continue; /* absent -> next row */
            cur_comp_bdf = comp;
        } else {
            cur_comp_bdf = PCI_HOSTBRIDGE_BDF;
        }
        cur_host_bdf = PCI_HOSTBRIDGE_BDF;
        cur_desc = &pci_desc[pci_chip[i].desc];
        return 1;
    }
    return 0;
}

/* Locate the descriptor record for a shadow region (0=C0000 .. 11=EC000). */
static const pci_rec_t *pci_rec_for(int region)
{
    unsigned char seg_hi = (unsigned char)(PCI_C0000_SEGHI + region * 4);
    int i;
    if (!cur_desc) return 0;
    for (i = 0; i < cur_desc->n_recs; i++)
        if (cur_desc->recs[i].seg_hi == seg_hi) return &cur_desc->recs[i];
    return 0;
}

static int pci_shadow_set(int region, int mode)
{
    const pci_rec_t *rec = pci_rec_for(region);
    int k;
    if (!rec) return HAL_ERR_UNSUP;             /* region not shadowable by this chipset */
    for (k = 0; k < rec->n_ops; k++) {
        const pci_op_t *op = &rec->ops[k];
        unsigned int   bdf = op->dev ? cur_comp_bdf : cur_host_bdf;
        unsigned char  old = pci_read8(bdf, op->reg);
        unsigned char  nv;
        if (mode == SHADOW_DISABLED) {
            /* revert: a set-op (or==and) clears the field; a clear-op (or==0) sets it */
            nv = (op->orm == 0) ? (unsigned char)(old | op->andm)
                                : (unsigned char)(old & ~op->andm);
        } else {
            nv = (unsigned char)((old & ~op->andm) | (op->orm & op->andm)); /* enable RW */
        }
        pci_write8(bdf, op->reg, nv);
    }
    return HAL_OK;
}

static int pci_shadow_get(int region)
{
    const pci_rec_t *rec = pci_rec_for(region);
    const pci_op_t  *op;
    unsigned char    v;
    if (!rec || rec->n_ops == 0) return SHADOW_DISABLED;
    op = &rec->ops[0];                          /* op 0 is always the host-bridge shadow reg */
    v  = pci_read8(cur_host_bdf, op->reg);
    return ((v & op->andm) == (op->orm & op->andm)) ? SHADOW_RW : SHADOW_DISABLED;
}

const chipset_ops_t ops_pci = {
    "PCI shadow UMB", "PCI chipset", "386+", 0,
    pci_probe,
    0, 0, 0, 0,                                 /* cache: n/a */
    0, 0, 0, 0, 0, 0,                           /* non-cacheable regions: n/a */
    12, pci_shadow_get, pci_shadow_set,         /* 12 shadow regions: C0000-EFFFF */
    0, 0,                                       /* a20: n/a */
    0, 0, 0, 0,                                 /* reg window: n/a */
    0, 0, 0                                     /* info_only, index/data ports: n/a */
};
