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

/* 8086-safe 386+ CPU check (FLAGS bits 12-15: stuck high on 8086, stuck low on
 * 286, writable on 386+). MUST gate mechanism #1 below: the CHIP blob runs on
 * every CPU at INIT, and executing .386 `out dx, eax` on an 8088/286 faults/hangs! */
static int pci_cpu_is_386(void);
#pragma aux pci_cpu_is_386 =    \
    "pushf"                     \
    "pushf"                     \
    "pop    cx"                 \
    "mov    ax, cx"             \
    "and    ax, 0FFFh"          \
    "push   ax"                 \
    "popf"                      \
    "pushf"                     \
    "pop    ax"                 \
    "and    ax, 0F000h"         \
    "cmp    ax, 0F000h"         \
    "je     no386"              \
    "mov    ax, cx"             \
    "or     ax, 0F000h"         \
    "push   ax"                 \
    "popf"                      \
    "pushf"                     \
    "pop    ax"                 \
    "and    ax, 0F000h"         \
    "jz     no386"              \
    "mov    ax, 1"              \
    "jmp    done"               \
    "no386:"                    \
    "xor    ax, ax"             \
    "done:"                     \
    "popf"                      \
    value  [ax]                 \
    modify [cx];

/* 32-bit port I/O for PCI config mechanism #1 (0xCF8/0xCFC). These use 386+
 * opcodes, so they are defined HERE -- ck_pci.c is CHIP-blob-only (built solely
 * under the PCI=1 knob), so they never reach the byte-identical resident. Pragmas
 * lifted from cache-kit CK_IO.C. A 32-bit value occupies a 16-bit register PAIR:
 * io_read_dword returns DX:AX (DX=high); io_write_dword takes port=DX, val=CX:BX. */
unsigned long io_read_dword(unsigned int port);
#pragma aux io_read_dword =     \
    ".386"                      \
    "in     eax, dx"            \
    "mov    edx, eax"           \
    "shr    edx, 16"            \
    parm   [dx]                 \
    value  [dx ax];
void io_write_dword(unsigned int port, unsigned long val);
#pragma aux io_write_dword =    \
    ".386"                      \
    "mov    ax, cx"             \
    "shl    eax, 16"            \
    "mov    ax, bx"             \
    "out    dx, eax"            \
    parm   [dx] [cx bx]         \
    modify [ax];

/* Primary transport: PCI BIOS (INT 1Ah). The pci_* dispatchers below fall back to
 * mechanism #1 when bios_present() reports no BIOS. */
static int bios_present(void)              /* B101 -> DX='PCI'(0x4350) */
{
    union REGS r;
    r.w.ax = 0xB101;
    int86(0x1A, &r, &r);
    return (!r.w.cflag && r.h.ah == 0 && r.w.dx == 0x4350);
}
static int bios_find(unsigned int vendor, unsigned int device, unsigned int *bdf)
{                                          /* B102, CX=device DX=vendor SI=index -> BX=bdf */
    union REGS r;
    r.w.ax = 0xB102; r.w.cx = device; r.w.dx = vendor; r.w.si = 0;
    int86(0x1A, &r, &r);
    if (r.w.cflag || r.h.ah) return 0;
    *bdf = r.w.bx;
    return 1;
}
static unsigned char bios_read8(unsigned int bdf, unsigned int reg)
{                                          /* B108, BX=bdf DI=reg -> CL */
    union REGS r;
    r.w.ax = 0xB108; r.w.bx = bdf; r.w.di = reg;
    int86(0x1A, &r, &r);
    return r.h.cl;
}
static void bios_write8(unsigned int bdf, unsigned int reg, unsigned char val)
{                                          /* B10B, BX=bdf DI=reg CL=val */
    union REGS r;
    r.w.ax = 0xB10B; r.w.bx = bdf; r.w.di = reg; r.h.cl = val;
    int86(0x1A, &r, &r);
}

#else /* ---- host: direct config-space sim + a 0xCF8/0xCFC mechanism-#1 sim ---- */

#define PCISIM_MAX 8
static struct { unsigned int bdf; unsigned char cfg[256]; int used; } sim_dev[PCISIM_MAX];
static int sim_present;
static unsigned long sim_cf8;    /* mechanism-#1 CONFIG_ADDRESS latch */
static int           sim_mech1;  /* 1 => model a no-BIOS box with working mechanism #1 */
static int           sim_is386 = 1; /* 0 => model pre-386 CPU (mechanism #1 forbidden) */

void pcisim_reset(void)
{
    int i;
    sim_present = 0; sim_cf8 = 0; sim_mech1 = 0; sim_is386 = 1;
    for (i = 0; i < PCISIM_MAX; i++) sim_dev[i].used = 0;
}
void pcisim_set_cpu(int is386) { sim_is386 = is386 ? 1 : 0; }
static int pci_cpu_is_386(void) { return sim_is386; }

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

static int bios_present(void) { return sim_present; }

static int bios_find(unsigned int vendor, unsigned int device, unsigned int *bdf)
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

static unsigned char bios_read8(unsigned int bdf, unsigned int reg) { return pcisim_get(bdf, reg); }
static void bios_write8(unsigned int bdf, unsigned int reg, unsigned char val) { pcisim_set(bdf, reg, val); }

/* Mechanism-#1 simulation: a CONFIG_ADDRESS (0xCF8) latch + CONFIG_DATA (0xCFC)
 * dword access over the SAME sim_dev[] config space, so the shared m1_* transport
 * (address build, byte-lane shifts, presence readback, bus-0 scan) is exercised on
 * host. pcisim_set_mech1(1) models a machine with NO PCI BIOS but working mechanism
 * #1 -- exactly the fallback scenario. Off by default (existing tests use BIOS). */
static void sim_m1_decode(unsigned int *bdf, unsigned int *reg)
{
    *bdf = (unsigned int)((((sim_cf8 >> 16) & 0xFF) << 8)
                        | (((sim_cf8 >> 11) & 0x1F) << 3)
                        |  ((sim_cf8 >> 8)  & 0x07));
    *reg = (unsigned int)(sim_cf8 & 0xFC);
}
unsigned long io_read_dword(unsigned int port)
{
    unsigned int bdf, reg; int s;
    if (port == 0xCF8) return sim_mech1 ? sim_cf8 : 0xFFFFFFFFUL;
    if (port != 0xCFC || !sim_mech1 || !(sim_cf8 & 0x80000000UL)) return 0xFFFFFFFFUL;
    sim_m1_decode(&bdf, &reg);
    s = sim_slot(bdf);
    if (s < 0) return 0xFFFFFFFFUL;
    return  (unsigned long)sim_dev[s].cfg[reg]
         | ((unsigned long)sim_dev[s].cfg[reg + 1] << 8)
         | ((unsigned long)sim_dev[s].cfg[reg + 2] << 16)
         | ((unsigned long)sim_dev[s].cfg[reg + 3] << 24);
}
void io_write_dword(unsigned int port, unsigned long val)
{
    unsigned int bdf, reg; int s;
    if (port == 0xCF8) { sim_cf8 = val; return; }
    if (port != 0xCFC || !sim_mech1 || !(sim_cf8 & 0x80000000UL)) return;
    sim_m1_decode(&bdf, &reg);
    s = sim_slot(bdf);
    if (s < 0) return;
    sim_dev[s].cfg[reg]     = (unsigned char)(val & 0xFF);
    sim_dev[s].cfg[reg + 1] = (unsigned char)((val >> 8)  & 0xFF);
    sim_dev[s].cfg[reg + 2] = (unsigned char)((val >> 16) & 0xFF);
    sim_dev[s].cfg[reg + 3] = (unsigned char)((val >> 24) & 0xFF);
}
void pcisim_set_mech1(int on) { sim_mech1 = on ? 1 : 0; if (on) sim_present = 0; }

#endif /* transport */

/*--------------------------------------------------------------------------
 * Public transport: INT 1Ah PCI BIOS primary, config-mechanism-#1 fallback.
 *
 * pci_present() picks the mode (BIOS if B101 answers, else mechanism #1 if the
 * 0xCF8 enable-bit reads back and 0:0.0 has a real vendor); read/write/find then
 * dispatch on it. Mechanism #1 is 32-bit I/O, so 386+ only -- which every PCI
 * machine is -- and ck_pci.c is INIT/CHIP-blob-only, so none of this reaches the
 * resident. bdf = (bus<<8)|(dev<<3)|func, matching the PCI BIOS BX form.
 *------------------------------------------------------------------------*/
#define PCI_CFG_ADDR  0x0CF8u
#define PCI_CFG_DATA  0x0CFCu
#define PCI_ENABLE    0x80000000UL

static int g_pci_mode;   /* 0 = none, 1 = BIOS INT 1Ah, 2 = mechanism #1 */

static unsigned long m1_addr(unsigned int bdf, unsigned int reg)
{
    unsigned long bus = (bdf >> 8) & 0xFF, dev = (bdf >> 3) & 0x1F, fn = bdf & 0x07;
    return PCI_ENABLE | (bus << 16) | (dev << 11) | (fn << 8) | (reg & 0xFC);
}
static int m1_present(void)
{
    unsigned long saved, id;
    if (!pci_cpu_is_386()) return 0;                   /* NEVER run .386 32-bit I/O on 8086/286 */
    saved = io_read_dword(PCI_CFG_ADDR);
    io_write_dword(PCI_CFG_ADDR, PCI_ENABLE);          /* enable bit only -> 0:0.0 reg 0 */
    if ((io_read_dword(PCI_CFG_ADDR) & PCI_ENABLE) != PCI_ENABLE) {
        io_write_dword(PCI_CFG_ADDR, saved);
        return 0;                                      /* no mechanism #1 */
    }
    id = io_read_dword(PCI_CFG_DATA);                  /* vendor/device of the host bridge */
    if (id == 0xFFFFFFFFUL || id == 0x00000000UL) {
        io_write_dword(PCI_CFG_ADDR, saved);
        return 0;
    }
    return 1;
}
/* Byte access is always a dword read/RMW at the aligned register + a C lane shift,
 * which avoids host bridges that don't decode byte writes to 0xCFD-0xCFF. */
static unsigned char m1_read8(unsigned int bdf, unsigned int reg)
{
    io_write_dword(PCI_CFG_ADDR, m1_addr(bdf, reg));
    return (unsigned char)(io_read_dword(PCI_CFG_DATA) >> ((reg & 3) * 8));
}
static void m1_write8(unsigned int bdf, unsigned int reg, unsigned char val)
{
    unsigned int  sh = (reg & 3) * 8;
    unsigned long d;
    io_write_dword(PCI_CFG_ADDR, m1_addr(bdf, reg));
    d = io_read_dword(PCI_CFG_DATA);
    d = (d & ~(0xFFUL << sh)) | ((unsigned long)val << sh);
    io_write_dword(PCI_CFG_DATA, d);
}
/* Bus-0 scan for a vendor:device (the companion/ISA-bridge disambiguation target;
 * host bridge + PIIX-class companions are always on bus 0). */
static int m1_find(unsigned int vendor, unsigned int device, unsigned int *bdf)
{
    unsigned int dev, fn;
    for (dev = 0; dev < 32; dev++) {
        for (fn = 0; fn < 8; fn++) {
            unsigned int cand = (unsigned int)((dev << 3) | fn);   /* bus 0 */
            unsigned int ven  = m1_read8(cand, 0) | (m1_read8(cand, 1) << 8);
            if (ven == 0xFFFF || ven == 0x0000) { if (fn == 0) break; else continue; }
            if (ven == vendor &&
                (unsigned int)(m1_read8(cand, 2) | (m1_read8(cand, 3) << 8)) == device) {
                *bdf = cand; return 1;
            }
            if (fn == 0 && !(m1_read8(cand, 0x0E) & 0x80)) break;  /* single-function device */
        }
    }
    return 0;
}

int pci_present(void)
{
    if (bios_present()) { g_pci_mode = 1; return 1; }
    if (m1_present())   { g_pci_mode = 2; return 1; }
    g_pci_mode = 0;
    return 0;
}
int pci_find(unsigned int vendor, unsigned int device, unsigned int *bdf)
{ return (g_pci_mode == 2) ? m1_find(vendor, device, bdf) : bios_find(vendor, device, bdf); }
unsigned char pci_read8(unsigned int bdf, unsigned int reg)
{ return (g_pci_mode == 2) ? m1_read8(bdf, reg) : bios_read8(bdf, reg); }
void pci_write8(unsigned int bdf, unsigned int reg, unsigned char val)
{ if (g_pci_mode == 2) m1_write8(bdf, reg, val); else bios_write8(bdf, reg, val); }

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
