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

/* 8086-safe 386+ real-mode check (FLAGS bits 12-15 + SMSW PE==0 so V86 mode
 * declines direct 0xCF8 I/O). Wrapped in a non-inlined helper so the pragma's
 * labels are emitted at most once. */
static int pci_cpu_is_386_asm(void);
#pragma aux pci_cpu_is_386_asm = \
    "pushf"                      \
    "cli"                        \
    "pushf"                      \
    "pop    cx"                  \
    "mov    ax, cx"              \
    "and    ax, 0FFFh"           \
    "push   ax"                  \
    "popf"                       \
    "pushf"                      \
    "pop    ax"                  \
    "and    ax, 0F000h"          \
    "cmp    ax, 0F000h"          \
    "je     p386_no"             \
    "mov    ax, cx"              \
    "or     ax, 0F000h"          \
    "push   ax"                  \
    "popf"                       \
    "pushf"                      \
    "pop    ax"                  \
    "and    ax, 0F000h"          \
    "jz     p386_no"             \
    ".286"                       \
    "smsw   ax"                  \
    "test   al, 1"               \
    "jnz    p386_no"             \
    "mov    ax, 1"               \
    "jmp    p386_done"           \
    "p386_no:"                   \
    "xor    ax, ax"              \
    "p386_done:"                 \
    "popf"                       \
    value  [ax]                  \
    modify [cx];

static int pci_cpu_is_386(void) { return pci_cpu_is_386_asm(); }

static unsigned int pci_irq_save_cli(void);
#pragma aux pci_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void pci_irq_restore(unsigned int f);
#pragma aux pci_irq_restore = "push ax" "popf" parm [ax];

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

/* Primary transport: PCI BIOS (INT 1Ah) via inline pragmas (avoids pulling
 * Watcom's 1.7 KB _DoINTR_/segread int86 runtime into the CHIP blob!).
 * Per PCI BIOS 2.1 s4.1.1, verifies the full 32-bit EDX == 'PCI ' (20494350h);
 * gated by pci_cpu_is_386() in bios_present() so .386 never runs on 8086/286. */
static int bios_present_asm(void);
#pragma aux bios_present_asm = \
    ".386"                     \
    "push edx"                 \
    "mov ax, 0B101h"           \
    "xor bx, bx"               \
    "xor cx, cx"               \
    "xor edx, edx"             \
    "xor di, di"               \
    "int 1Ah"                  \
    "jc  bp_no"                \
    "test ah, ah"              \
    "jnz bp_no"                \
    "cmp edx, 20494350h"       \
    "jne bp_no"                \
    "mov ax, 1"                \
    "jmp short bp_ok"          \
    "bp_no: xor ax, ax"        \
    "bp_ok: pop edx"           \
    value  [ax]                \
    modify [ax bx cx di];

/* Returns DX=0,AX=BDF on found; DX=1 on AH=86h (DEVICE_NOT_FOUND);
 * DX=2 on any other BIOS transport error (HR7). */
static unsigned long bios_find_asm(unsigned int vendor, unsigned int device);
#pragma aux bios_find_asm =    \
    "mov ax, 0B102h"           \
    "xor si, si"               \
    "xor bx, bx"               \
    "int 1Ah"                  \
    "jc  bf_chk"               \
    "test ah, ah"              \
    "jnz bf_chk"               \
    "mov ax, bx"               \
    "xor dx, dx"               \
    "jmp short bf_ok"          \
    "bf_chk:"                  \
    "cmp ah, 86h"              \
    "jne bf_err"               \
    "xor ax, ax"               \
    "mov dx, 1"                \
    "jmp short bf_ok"          \
    "bf_err:"                  \
    "xor ax, ax"               \
    "mov dx, 2"                \
    "bf_ok:"                   \
    parm   [dx] [cx]           \
    value  [dx ax]             \
    modify [ax bx cx dx si];

static unsigned int bios_read8_asm(unsigned int bdf, unsigned int reg);
#pragma aux bios_read8_asm =   \
    "mov ax, 0B108h"           \
    "mov cl, 0FFh"             \
    "int 1Ah"                  \
    "jc  br_no"                \
    "test ah, ah"              \
    "jnz br_no"                \
    "xor ah, ah"               \
    "mov al, cl"               \
    "jmp short br_ok"          \
    "br_no: mov ax, 0FFFFh"    \
    "br_ok:"                   \
    parm   [bx] [di]           \
    value  [ax]                \
    modify [ax cx];

static int bios_write8_asm(unsigned int bdf, unsigned int reg, unsigned char val);
#pragma aux bios_write8_asm =  \
    "mov ax, 0B10Bh"           \
    "int 1Ah"                  \
    "jc  bw_no"                \
    "test ah, ah"              \
    "jnz bw_no"                \
    "mov ax, 1"                \
    "jmp short bw_ok"          \
    "bw_no: xor ax, ax"        \
    "bw_ok:"                   \
    parm   [bx] [di] [cl]      \
    value  [ax]                \
    modify [ax];

static int bios_present(void)
{
    if (!pci_cpu_is_386()) return 0;
    return bios_present_asm();
}
static int bios_find_status(unsigned int vendor, unsigned int device, unsigned int *bdf)
{
    unsigned long r = bios_find_asm(vendor, device);
    unsigned int  st = (unsigned int)(r >> 16);
    if (st == 0u) { *bdf = (unsigned int)(r & 0xFFFFUL); return 1; }
    if (st == 1u) return 0;          /* AH=86h: genuinely absent */
    return -1;                       /* BIOS transport error */
}
static int bios_read8_ok(unsigned int bdf, unsigned int reg, unsigned char *out)
{
    unsigned int r = bios_read8_asm(bdf, reg);
    if (r > 0xFFu) { if (out) *out = 0xFF; return 0; }
    if (out) *out = (unsigned char)r;
    return 1;
}
static int bios_write8_ok(unsigned int bdf, unsigned int reg, unsigned char val)
{
    return bios_write8_asm(bdf, reg, val);
}
static unsigned char bios_read8(unsigned int bdf, unsigned int reg)
{
    unsigned char v = 0xFF;
    (void)bios_read8_ok(bdf, reg, &v);
    return v;
}
static void bios_write8(unsigned int bdf, unsigned int reg, unsigned char val)
{
    (void)bios_write8_ok(bdf, reg, val);
}

#else /* ---- host: direct config-space sim + a 0xCF8/0xCFC mechanism-#1 sim ---- */

#define PCISIM_MAX 8
static struct { unsigned int bdf; unsigned char cfg[256]; int used; } sim_dev[PCISIM_MAX];
static int sim_present;
static unsigned long sim_cf8;    /* mechanism-#1 CONFIG_ADDRESS latch */
static int           sim_mech1;  /* 1 => model a no-BIOS box with working mechanism #1 */
static int           sim_is386 = 1; /* 0 => model pre-386 CPU (mechanism #1 forbidden) */
static int           sim_find_err;  /* 1 => bios_find_status returns -1 (transport error) */

void pcisim_reset(void)
{
    int i;
    sim_present = 0; sim_cf8 = 0; sim_mech1 = 0; sim_is386 = 1; sim_find_err = 0;
    for (i = 0; i < PCISIM_MAX; i++) sim_dev[i].used = 0;
}
void pcisim_set_cpu(int is386) { sim_is386 = is386 ? 1 : 0; }
void pcisim_set_find_err(int err) { sim_find_err = err ? 1 : 0; }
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

static int bios_find_status(unsigned int vendor, unsigned int device, unsigned int *bdf)
{
    int i;
    if (sim_find_err) return -1;
    for (i = 0; i < PCISIM_MAX; i++) {
        if (!sim_dev[i].used) continue;
        if ((sim_dev[i].cfg[0] | (sim_dev[i].cfg[1] << 8)) != (int)vendor) continue;
        if ((sim_dev[i].cfg[2] | (sim_dev[i].cfg[3] << 8)) != (int)device) continue;
        *bdf = sim_dev[i].bdf;
        return 1;
    }
    return 0;
}

static int bios_read8_ok(unsigned int bdf, unsigned int reg, unsigned char *out)
{
    int s = sim_slot(bdf);
    if (s < 0) { if (out) *out = 0xFF; return 0; }
    if (out) *out = sim_dev[s].cfg[reg & 0xFF];
    return 1;
}
static int bios_write8_ok(unsigned int bdf, unsigned int reg, unsigned char val)
{
    int s = sim_slot(bdf);
    if (s < 0) return 0;
    sim_dev[s].cfg[reg & 0xFF] = val;
    return 1;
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
    unsigned long saved, rb, id;
#if defined(__WATCOMC__)
    unsigned int flags;
#endif
    if (!pci_cpu_is_386()) return 0;                   /* NEVER run .386 32-bit I/O on 8086/286/V86 */
#if defined(__WATCOMC__)
    flags = pci_irq_save_cli();
#endif
    saved = io_read_dword(PCI_CFG_ADDR);
    io_write_dword(PCI_CFG_ADDR, PCI_ENABLE);          /* enable bit only -> 0:0.0 reg 0 */
    rb = io_read_dword(PCI_CFG_ADDR);
    /* Exact equality == PCI_ENABLE rejects floating 0xFFFFFFFF (bits [30:24]
     * and [1:0] are hardwired 0 in PCI Mechanism #1 CONFIG_ADDRESS). */
    if (rb != PCI_ENABLE) {
        /* NEVER write 0xFFFFFFFF back to 0xCF8: bit 2 of 0xCF9 triggers a
         * hard CPU reset on Mechanism #2 / split-bus boards! */
        io_write_dword(PCI_CFG_ADDR, (saved == 0xFFFFFFFFUL) ? 0UL : saved);
#if defined(__WATCOMC__)
        pci_irq_restore(flags);
#endif
        return 0;
    }
    id = io_read_dword(PCI_CFG_DATA);                  /* vendor/device of the host bridge */
    io_write_dword(PCI_CFG_ADDR, (saved == 0xFFFFFFFFUL) ? 0UL : saved);
#if defined(__WATCOMC__)
    pci_irq_restore(flags);
#endif
    if (id == 0xFFFFFFFFUL || id == 0x00000000UL) return 0;
    return 1;
}
static unsigned char m1_read8(unsigned int bdf, unsigned int reg)
{
    unsigned long saved;
    unsigned char v;
#if defined(__WATCOMC__)
    unsigned int flags = pci_irq_save_cli();
#endif
    saved = io_read_dword(PCI_CFG_ADDR);
    io_write_dword(PCI_CFG_ADDR, m1_addr(bdf, reg));
    v = (unsigned char)(io_read_dword(PCI_CFG_DATA) >> ((reg & 3) * 8));
    io_write_dword(PCI_CFG_ADDR, (saved == 0xFFFFFFFFUL) ? 0UL : saved);
#if defined(__WATCOMC__)
    pci_irq_restore(flags);
#endif
    return v;
}
static void m1_write8(unsigned int bdf, unsigned int reg, unsigned char val)
{
    unsigned int  sh = (reg & 3) * 8;
    unsigned long saved, d;
#if defined(__WATCOMC__)
    unsigned int flags = pci_irq_save_cli();
#endif
    saved = io_read_dword(PCI_CFG_ADDR);
    io_write_dword(PCI_CFG_ADDR, m1_addr(bdf, reg));
    d = io_read_dword(PCI_CFG_DATA);
    d = (d & ~(0xFFUL << sh)) | ((unsigned long)val << sh);
    io_write_dword(PCI_CFG_DATA, d);
    io_write_dword(PCI_CFG_ADDR, (saved == 0xFFFFFFFFUL) ? 0UL : saved);
#if defined(__WATCOMC__)
    pci_irq_restore(flags);
#endif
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
static int pci_find_status(unsigned int vendor, unsigned int device, unsigned int *bdf)
{ return (g_pci_mode == 2) ? m1_find(vendor, device, bdf) : bios_find_status(vendor, device, bdf); }
int pci_find(unsigned int vendor, unsigned int device, unsigned int *bdf)
{ return (pci_find_status(vendor, device, bdf) == 1) ? 1 : 0; }
static int pci_read8_ok(unsigned int bdf, unsigned int reg, unsigned char *out)
{
    if (g_pci_mode == 2) { if (out) *out = m1_read8(bdf, reg); return 1; }
    return bios_read8_ok(bdf, reg, out);
}
static int pci_write8_ok(unsigned int bdf, unsigned int reg, unsigned char val)
{
    if (g_pci_mode == 2) { m1_write8(bdf, reg, val); return 1; }
    return bios_write8_ok(bdf, reg, val);
}
#ifndef CHIP_MIN
unsigned char pci_read8(unsigned int bdf, unsigned int reg)
{ return (g_pci_mode == 2) ? m1_read8(bdf, reg) : bios_read8(bdf, reg); }
void pci_write8(unsigned int bdf, unsigned int reg, unsigned char val)
{ if (g_pci_mode == 2) m1_write8(bdf, reg, val); else bios_write8(bdf, reg, val); }
#endif

/*--------------------------------------------------------------------------
 * Detection + descriptor apply (shared target/host)
 *------------------------------------------------------------------------*/
#define PCI_HOSTBRIDGE_BDF 0x0000u          /* bus0 / dev0 / func0 */
#define PCI_C0000_SEGHI    0xC0             /* region 0 base >> 8   */

static const pci_desc_t *cur_desc;          /* matched chipset descriptor */
static unsigned int      cur_host_bdf;
static unsigned int      cur_comp_bdf;      /* companion (ISA bridge) for dev_flag=1 */
static int               g_pci_rejected;    /* 1 => PCI bus present & bridge rejected */

int pci_was_rejected(void) { return g_pci_rejected; }

/* Check whether a descriptor has any companion-device (op->dev != 0) ops. */
static int desc_uses_companion(const pci_desc_t *d)
{
    int i, k;
    for (i = 0; i < d->n_recs; i++)
        for (k = 0; k < d->recs[i].n_ops; k++)
            if (d->recs[i].ops[k].dev) return 1;
    return 0;
}

/* Probe: PCI present -> read host bridge -> match table (+ companion). */
static int pci_probe(void)
{
    unsigned int ven, dev, comp;
    unsigned char v0, v1, d0, d1;
    int i;

    cur_desc = 0;
    g_pci_rejected = 0;
    if (!pci_present()) return 0;

    if (!pci_read8_ok(PCI_HOSTBRIDGE_BDF, 0, &v0) ||
        !pci_read8_ok(PCI_HOSTBRIDGE_BDF, 1, &v1) ||
        !pci_read8_ok(PCI_HOSTBRIDGE_BDF, 2, &d0) ||
        !pci_read8_ok(PCI_HOSTBRIDGE_BDF, 3, &d1)) {
        g_pci_rejected = 1;
        return 0;
    }
    ven = v0 | ((unsigned int)v1 << 8);
    dev = d0 | ((unsigned int)d1 << 8);

    for (i = 0; i < PCI_N_CHIPS; i++) {
        if (pci_chip[i].vendor != ven || pci_chip[i].device != dev) continue;
        /* Check companion disambiguation BEFORE PCI_DESC_REJECT so blacklisted
         * pairings (e.g. VIA 1106:3091 + 0686) reject immediately instead of
         * falling through to a generic fallback row! */
        if (pci_chip[i].disambig) {
            int fr = pci_find_status(ven, pci_chip[i].disambig, &comp);
            if (fr < 0) { g_pci_rejected = 1; return 0; }  /* transport error: never bypass reject row (HR7) */
            if (fr == 0) continue;
            cur_comp_bdf = comp;
        } else {
            cur_comp_bdf = PCI_HOSTBRIDGE_BDF;
        }
        if (pci_chip[i].desc == PCI_DESC_REJECT || pci_chip[i].flag10 > 1) {
            g_pci_rejected = 1;
            return 0;                                   /* explicitly blacklisted */
        }

        cur_host_bdf = PCI_HOSTBRIDGE_BDF;
        cur_desc = &pci_desc[pci_chip[i].desc];

        /* If descriptor writes companion regs (op->dev != 0) without explicit
         * disambig (e.g. VIA PM133 1106:0605 -> pci_d8), locate the VIA ISA
         * southbridge so we never corrupt northbridge 0x0000! */
        if (!pci_chip[i].disambig && desc_uses_companion(cur_desc)) {
            static const unsigned int via_sb[] = { 0x0686u, 0x0596u, 0x0586u, 0x8231u, 0u };
            int s;
            int found = 0;
            if (ven == 0x1106u) {
                for (s = 0; via_sb[s]; s++) {
                    int fr = pci_find_status(ven, via_sb[s], &comp);
                    if (fr < 0) { cur_desc = 0; g_pci_rejected = 1; return 0; }
                    if (fr == 1) {
                        cur_comp_bdf = comp;
                        found = 1;
                        break;
                    }
                }
            }
            if (!found) { cur_desc = 0; g_pci_rejected = 1; return 0; }
        }
        return 1;
    }
    /* Unknown PCI host bridge on a confirmed PCI bus: do NOT fall through to
     * legacy ISA 0x22/0x24 probes! */
    g_pci_rejected = 1;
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

/* Report the contiguous span [first_region, first_region + count) of 16 KB
 * regions that share ANY host-bridge register bit (andm OR orm, across all
 * ops[k]) with `region` (i810 64 KB, Poulsbo 192 KB, VIA ops[1] 0x52, SiS 501
 * OR-only 0x53 bit 0x20, etc.). */
int pci_region_granularity(int region, int *first_region)
{
    const pci_rec_t *rec = pci_rec_for(region);
    int lo = region, hi = region, r, j, k;
    if (first_region) *first_region = region;
    if (!rec || rec->n_ops == 0) return 1;

    for (r = 0; r < 12; r++) {
        const pci_rec_t *other = pci_rec_for(r);
        int shares = 0;
        if (!other || other->n_ops == 0) continue;
        for (j = 0; j < rec->n_ops && !shares; j++) {
            unsigned char rmask = (unsigned char)(rec->ops[j].andm | rec->ops[j].orm);
            if (rmask == 0) continue;
            for (k = 0; k < other->n_ops; k++) {
                unsigned char omask = (unsigned char)(other->ops[k].andm | other->ops[k].orm);
                /* Match BOTH host-bridge (dev==0) AND companion (dev!=0) shared
                 * register bits (e.g. Intel PIIX 0x4E bit 6 across E000..EC00, MR6). */
                if (other->ops[k].dev == rec->ops[j].dev &&
                    other->ops[k].reg == rec->ops[j].reg &&
                    (omask & rmask) != 0) {
                    shares = 1;
                    break;
                }
            }
        }
        if (shares) {
            if (r < lo) lo = r;
            if (r > hi) hi = r;
        }
    }
    if (first_region) *first_region = lo;
    return hi - lo + 1;
}

int pci_group_snapshot(int first_region, int count, pci_reg_snap_t *snap, int max_snap)
{
    int n = 0, r, k, j;
    for (r = first_region; r < first_region + count; r++) {
        const pci_rec_t *rec = pci_rec_for(r);
        if (!rec) continue;
        for (k = 0; k < rec->n_ops; k++) {
            const pci_op_t *op = &rec->ops[k];
            unsigned int  bdf = op->dev ? cur_comp_bdf : cur_host_bdf;
            unsigned char val;
            int dup = 0;
            for (j = 0; j < n; j++) {
                if (snap[j].bdf == bdf && snap[j].reg == op->reg) { dup = 1; break; }
            }
            if (dup) continue;
            if (n >= max_snap) return -1;
            if (!pci_read8_ok(bdf, op->reg, &val)) return -1;
            snap[n].bdf = bdf;
            snap[n].reg = op->reg;
            snap[n].val = val;
            n++;
        }
    }
    return n;
}

int pci_group_restore(const pci_reg_snap_t *snap, int n)
{
    int i, ok = 1;
    for (i = n - 1; i >= 0; i--)
        if (!pci_write8_ok(snap[i].bdf, snap[i].reg, snap[i].val)) ok = 0;
    return ok;
}

static int pci_shadow_set(int region, int mode)
{
    const pci_rec_t *rec = pci_rec_for(region);
    int k;
    if (!rec) return HAL_ERR_UNSUP;             /* region not shadowable by this chipset */
    for (k = 0; k < rec->n_ops; k++) {
        const pci_op_t *op = &rec->ops[k];
        unsigned int   bdf = op->dev ? cur_comp_bdf : cur_host_bdf;
        unsigned char  old, nv;
        if (mode == SHADOW_DISABLED) {
            if (op->dev) continue;
            if (!pci_read8_ok(bdf, op->reg, &old)) return HAL_ERR_HW;
            nv = (op->orm == 0) ? (unsigned char)(old | op->andm)
                                : (unsigned char)(old & ~op->andm);
        } else {
            if (!pci_read8_ok(bdf, op->reg, &old)) return HAL_ERR_HW;
            /* UMBPCI @0x4A02 formula: (old & ~andm) | orm (do NOT mask orm
             * with andm -- SiS 501 {0x53,0,0x00,0x20} & SiS 496 need bits outside andm!) */
            nv = (unsigned char)((old & ~op->andm) | op->orm);
        }
        if (!pci_write8_ok(bdf, op->reg, nv)) return HAL_ERR_HW;
    }
    return HAL_OK;
}

#ifndef CHIP_MIN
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
#endif

const chipset_ops_t ops_pci = {
#ifdef CHIP_MIN
    0, 0, 0, 0, pci_probe, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    12, 0, pci_shadow_set, 0, 0, 0, 0, 0, 0, 0, 0, 0
#else
    "PCI shadow UMB", "PCI chipset", "386+", 0,
    pci_probe,
    0, 0, 0, 0,                                 /* cache: n/a */
    0, 0, 0, 0, 0, 0,                           /* non-cacheable regions: n/a */
    12, pci_shadow_get, pci_shadow_set,         /* 12 shadow regions: C0000-EFFFF */
    0, 0,                                       /* a20: n/a */
    0, 0, 0, 0,                                 /* reg window: n/a */
    0, 0, 0                                     /* info_only, index/data ports: n/a */
#endif
};
