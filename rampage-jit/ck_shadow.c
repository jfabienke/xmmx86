/*============================================================================
 * ck_shadow.c - generic per-region shadow-RAM UMB engine + lifted chipset
 * descriptors (UMB_DRVR 5.22 register-model catalog).
 *
 * The catalog RE (scratchpad/umbdrvr + docs/re/UMBDRVR_CATALOG) showed the ~19
 * shadow-RAM UMB chipsets collapse into a few ACCESS CLASSES over an index/data
 * register file:
 *   Class A  0x22 index / 0x23 data (C&T-standard) - NEAT, SCAT (own ops), plus
 *            Forex, C&T-386 82C30x, ETEQ 82C491, SiS 85C401.
 *   Class B  0x22 index / 0x24 data                - C&T 82C28x, OPTi 82C496,
 *            OPTi 82C391/493, SiS 82C382.
 *   Class C  0xEC index / 0xED data (VLSI/SUNTAC)   - added in a later wave.
 * A single generic_shadow_set/get walks a shadow_desc_t (ports + polarity) via a
 * per-chipset bits() callback that maps a 16K region -> its enable/rom/wp
 * register+bit (the callback absorbs each chipset's granularity), so a new
 * chipset is a descriptor + a bits() table, not a new copy of the RMW logic.
 *
 * SAFETY: shadow-enable maps are grounded in each handler's CONFIRMED "force
 * open" writes (the 0xFF/0xF0/0x1F values that reveal which bits are enables);
 * where a per-64K write-protect bit is only INFERRED it is left untouched
 * (wp_present=0) rather than guessed. mm_claim_umb write/read-back VERIFYs every
 * block, so an imperfect map fails SAFE (0 UMBs, as NEAT/SCAT do on 86Box today)
 * rather than dangerously. All chipsets here stay behind the CHIP opt-in.
 *
 * Provenance: reverse-engineered from UMB_DRVR.SYS 5.22 (C. Blum, 1992) - HW
 * register facts (EU SW Directive Art. 5-6); see docs/re/UMBDRVR_CATALOG.md.
 *============================================================================*/

#include "ck_hal.h"

/* Target-only 16-bit word bus (TACT83442 /C=16). Defined HERE, not in ck_io.c, so
 * inpw/outpw land only in the CHIP blob and the lean resident stays byte-identical.
 * The host build gets the simulated io_read_word/io_write_word from ck_io.c. */
#if defined(__WATCOMC__)
#include <conio.h>
#include <i86.h>                /* MK_FP */
unsigned int io_read_word(unsigned int port)            { return (unsigned int)inpw(port); }
void         io_write_word(unsigned int port, unsigned int val) { outpw(port, (unsigned short)val); }
/* EISA machine gate for /C=10 OPTi 82C682 (lifted from cache-kit CK_IO.C check_eisa):
 * the "EISA" ROM signature at F000:FFD9. Target-only so it lands in the CHIP blob,
 * not the resident (ck_io.c links every XMS tier); the host build gets the simulated
 * version + cksim_set_eisa from ck_io.c. Pure memory read, no port I/O -> safe on any
 * machine, which is exactly why it gates the 0xC36-0xC3F nibble-bank probe. */
int ck_eisa_present(void)
{
    const unsigned char far *sig = (const unsigned char far *)MK_FP(0xF000, 0xFFD9);
    return (sig[0] == 'E' && sig[1] == 'I' && sig[2] == 'S' && sig[3] == 'A');
}
#endif

/*--- shared helpers (cache stub + port-aware raw register access) -----------
 * These 386/486-class chipsets have a real L2 cache, but UMB_DRVR does not touch
 * it and we model no cache regs -> report ENABLED (a safe no-op, as the 286 ops
 * do). reg_read/write_* back the ops-struct reg_read/reg_write for diagnostics. */
static int shadow_cache_stub(void) { return CACHE_ENABLED; }

static int reg_read_2223(int reg)
{
    if (reg < 0 || reg > 0xFF) return -1;
    return legacy_read_reg(0x22, 0x23, (unsigned char)reg);
}
static int reg_write_2223(int reg, int val)
{
    if (reg < 0 || reg > 0xFF || val < 0 || val > 0xFF) return HAL_ERR_PARAM;
    legacy_write_reg(0x22, 0x23, (unsigned char)reg, (unsigned char)val);
    return HAL_OK;
}
static int reg_read_2224(int reg)
{
    if (reg < 0 || reg > 0xFF) return -1;
    return legacy_read_reg(0x22, 0x24, (unsigned char)reg);
}
static int reg_write_2224(int reg, int val)
{
    if (reg < 0 || reg > 0xFF || val < 0 || val > 0xFF) return HAL_ERR_PARAM;
    legacy_write_reg(0x22, 0x24, (unsigned char)reg, (unsigned char)val);
    return HAL_OK;
}

/*--- generic per-region shadow engine --------------------------------------*/

typedef struct shadow_desc {
    unsigned int  idx_port, data_port;
    unsigned char en_active_low;    /* 1: a CLEAR enable bit turns shadow ON   */
    unsigned char rom_present;      /* 0: no separate ROM-enable register      */
    unsigned char rom_disable_sets; /* 1: SET rom bit disables ROM (NEAT-style);
                                     *  0: CLEAR rom bit disables ROM (SCAT)    */
    unsigned char wp_present;       /* 0: global R/W (no per-region WP touched) */
    unsigned char wp_protect_sets;  /* 1: SET wp bit = read-only                */
    void (*bits)(int region, unsigned char *rom_reg, int *rom_bit,
                 unsigned char *wp_reg, int *wp_bit,
                 unsigned char *en_reg, int *en_bit);
} shadow_desc_t;

static void sh_setbit(const shadow_desc_t *d, unsigned char reg, int bit, int want_set)
{
    unsigned char v = legacy_read_reg(d->idx_port, d->data_port, reg);
    if (want_set) v |= (unsigned char)(1u << bit);
    else          v &= (unsigned char)~(1u << bit);
    legacy_write_reg(d->idx_port, d->data_port, reg, v);
}

/* Enable(RO/RW) or disable a single 16K region. Order on enable: free the ROM
 * decode, set write-protect, then flip shadow-enable last; on disable, reverse. */
static int generic_shadow_set(const shadow_desc_t *d, int region, int mode)
{
    unsigned char rom_reg, wp_reg, en_reg;
    int rom_bit, wp_bit, en_bit;
    int enable = (mode == SHADOW_RO || mode == SHADOW_RW);

    if (mode != SHADOW_DISABLED && mode != SHADOW_RO && mode != SHADOW_RW)
        return HAL_ERR_PARAM;
    d->bits(region, &rom_reg, &rom_bit, &wp_reg, &wp_bit, &en_reg, &en_bit);

    if (enable) {
        if (d->rom_present && rom_reg != 0xFF)
            sh_setbit(d, rom_reg, rom_bit, d->rom_disable_sets);
        if (d->wp_present && wp_reg != 0xFF)
            sh_setbit(d, wp_reg, wp_bit,
                      (mode == SHADOW_RO) ? d->wp_protect_sets : !d->wp_protect_sets);
        if (en_reg != 0xFF)
            sh_setbit(d, en_reg, en_bit, !d->en_active_low);
    } else {
        if (en_reg != 0xFF)
            sh_setbit(d, en_reg, en_bit, d->en_active_low);
        if (d->rom_present && rom_reg != 0xFF)
            sh_setbit(d, rom_reg, rom_bit, !d->rom_disable_sets);
    }
    return HAL_OK;
}

static int generic_shadow_get(const shadow_desc_t *d, int region)
{
    unsigned char rom_reg, wp_reg, en_reg, v;
    int rom_bit, wp_bit, en_bit, on, romdis, ro;

    d->bits(region, &rom_reg, &rom_bit, &wp_reg, &wp_bit, &en_reg, &en_bit);

    if (en_reg != 0xFF) {
        v  = legacy_read_reg(d->idx_port, d->data_port, en_reg);
        on = (v >> en_bit) & 1;
        if (d->en_active_low) on = !on;
        if (!on) return SHADOW_DISABLED;
    }
    if (d->rom_present && rom_reg != 0xFF) {
        v = legacy_read_reg(d->idx_port, d->data_port, rom_reg);
        romdis = (v >> rom_bit) & 1;
        if (!d->rom_disable_sets) romdis = !romdis;
        if (!romdis) return SHADOW_DISABLED;   /* ROM still decoding -> not RAM */
    }
    if (!d->wp_present || wp_reg == 0xFF) return SHADOW_RW;
    v  = legacy_read_reg(d->idx_port, d->data_port, wp_reg);
    ro = (v >> wp_bit) & 1;
    if (!d->wp_protect_sets) ro = !ro;
    return ro ? SHADOW_RO : SHADOW_RW;
}

/* Common ops-struct tail (cache/nc/a20/reg fields) is filled per descriptor
 * below; these helpers come from ck_io.c / ck286.c. */
extern int generic_invd_flush(void);

/*============================================================================
 * Class A: 0x22/0x23  (C&T-standard transport, non-C&T register maps)
 *============================================================================*/

/*--- /C=04  C&T 82C302/307/311/351 (386DX) ---------------------------------
 * Detect: reg 0x09 bits2,3 clear AND reg 0x0D == 0xFF (all C-shadow off at boot;
 * also rejects a floating 0xFF bus, which sets 0x09 bits 2,3). Enable regs
 * 0x0D/0x0E/0x0F (C/D/E), per-16K, ACTIVE-LOW (driver writes ~mask). WP reg 0x09
 * per-64K but its bit map is INFERRED and overlaps the detect bits -> left
 * untouched (VERIFY-gated). 12 regions C0000-EFFFF (no F boot page).           */
static void c04_bits(int region, unsigned char *rr, int *rb,
                     unsigned char *wr, int *wb, unsigned char *er, int *eb)
{
    *rr = 0xFF; *rb = 0; *wr = 0xFF; *wb = 0;
    *er = (unsigned char)(0x0D + (region >> 2));   /* C=0x0D D=0x0E E=0x0F */
    *eb = region & 3;
}
static const shadow_desc_t d_c04 = { 0x22, 0x23, 1, 0, 0, 0, 0, c04_bits };
static int c04_probe(void)
{
    unsigned char r9 = legacy_read_reg(0x22, 0x23, 0x09);
    if (r9 & 0x0C) return 0;
    return (legacy_read_reg(0x22, 0x23, 0x0D) == 0xFF) ? 1 : 0;
}
static int c04_shadow_set(int r, int m) { return generic_shadow_set(&d_c04, r, m); }
static int c04_shadow_get(int r)        { return generic_shadow_get(&d_c04, r); }

const chipset_ops_t ops_ct_82c30x = {
    "C&T 82C30x (386)", "C&T", "B", 60,
    c04_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    12, c04_shadow_get, c04_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_2223, reg_write_2223,
    0, 0x22, 0x23
};

/*--- /C=06  ETEQ 82C491 "Cougar II" (386DX/486) ----------------------------
 * Detect: reg 0x12 bits1,3 set (0x0A). Force-open writes 0x13=0xFF, 0x14=0x0F ->
 * enable reg 0x13 = C/D per-16K (r0-7), reg 0x14 low nibble = E (r8-11), active
 * high. WP reg 0x12 per-64K [INFERRED] left untouched. reg 0x15 bit5 is the
 * D/E->top DRAM remap (not touched here; teardown is a whole-chip policy). 12
 * regions C0000-EFFFF (F has no R/W boot page).                                */
static void c06_bits(int region, unsigned char *rr, int *rb,
                     unsigned char *wr, int *wb, unsigned char *er, int *eb)
{
    *rr = 0xFF; *rb = 0; *wr = 0xFF; *wb = 0;
    if (region < 8) { *er = 0x13; *eb = region; }
    else            { *er = 0x14; *eb = region - 8; }   /* E in 0x14 low nibble */
}
static const shadow_desc_t d_c06 = { 0x22, 0x23, 0, 0, 0, 0, 0, c06_bits };
static int c06_probe(void)
{
    unsigned char r12 = legacy_read_reg(0x22, 0x23, 0x12);
    if (r12 == 0xFF) return 0;             /* floating bus (0xFF & 0x0A == 0x0A) */
    return ((r12 & 0x0A) == 0x0A) ? 1 : 0;
}
static int c06_shadow_set(int r, int m) { return generic_shadow_set(&d_c06, r, m); }
static int c06_shadow_get(int r)        { return generic_shadow_get(&d_c06, r); }

const chipset_ops_t ops_eteq_82c491 = {
    "ETEQ 82C491 (Cougar)", "ETEQ", "B", 58,
    c06_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    12, c06_shadow_get, c06_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_2223, reg_write_2223,
    0, 0x22, 0x23
};

/*--- /C=18  SiS 85C401 (486) -----------------------------------------------
 * Detect: reg 0x00 bits7,6 clear. Enable reg 0x63 = per-32K bitmap, six 32K
 * segments C0000-EFFFF (bits0-5); bits6,7 are the global write-window toggle
 * (not per region). 16K region r -> 32K bit r>>1. Protection is GLOBAL (no
 * per-region WP). 12 regions (six 32K) C0000-EFFFF.                            */
static void c18_bits(int region, unsigned char *rr, int *rb,
                     unsigned char *wr, int *wb, unsigned char *er, int *eb)
{
    *rr = 0xFF; *rb = 0; *wr = 0xFF; *wb = 0;
    *er = 0x63; *eb = region >> 1;                 /* per-32K */
}
static const shadow_desc_t d_c18 = { 0x22, 0x23, 0, 0, 0, 0, 0, c18_bits };
static int c18_probe(void)
{
    /* UMB_DRVR only checks reg0 bits7,6 clear (it trusts the user's /C=18), which
     * a zeroed/absent bus also satisfies. For AUTO-detect we additionally require
     * reg0 non-zero and non-float so an empty 0x22/0x23 bus can't false-match
     * [INFERRED strengthening; a real 85C401 reg0 carries a revision ID]. */
    unsigned char r0 = legacy_read_reg(0x22, 0x23, 0x00);
    if (r0 == 0x00 || r0 == 0xFF) return 0;
    return (r0 & 0xC0) ? 0 : 1;
}
static int c18_shadow_set(int r, int m) { return generic_shadow_set(&d_c18, r, m); }
static int c18_shadow_get(int r)        { return generic_shadow_get(&d_c18, r); }

const chipset_ops_t ops_sis_85c401 = {
    "SiS 85C401 (486)", "SiS", "B", 55,
    c18_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    12, c18_shadow_get, c18_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_2223, reg_write_2223,
    0, 0x22, 0x23
};

/*============================================================================
 * Class B: 0x22 index / 0x24 data  (OPTi / C&T-28x / SiS)
 *
 * SAFETY: on Intel PIIX/ICH PCI boards and discrete IBM 5170 AT decoders, I/O
 * ports 0x24-0x25 alias Master 8259A PIC ports 0x20-0x21. Writing bit 4 = 1 to
 * 0x24 issues 8259A ICW1 and locks up the machine! Detect PIC aliasing before
 * any 0x24 probe by checking whether 0x25 mirrors 0x21 (IMR != 0xFF) AND 0x24
 * mirrors 0x20.
 *============================================================================*/
#if defined(__WATCOMC__)
static unsigned int sh_irq_save_cli(void);
#pragma aux sh_irq_save_cli = "pushf" "pop ax" "cli" value [ax];
static void sh_irq_restore(unsigned int f);
#pragma aux sh_irq_restore = "push ax" "popf" parm [ax];
#endif

static unsigned int g_remp384_reclaimed_kb = 0;
unsigned int ck_shadow_reclaimed_kb(void)   { return g_remp384_reclaimed_kb; }
void         ck_shadow_reset_reclaimed(void){ g_remp384_reclaimed_kb = 0; }

static int pic_port24_aliased(void)
{
    unsigned char imr, p25, p20, p24;
#if defined(__WATCOMC__)
    unsigned int flags = sh_irq_save_cli();
#endif
    imr = io_read_byte(0x21);
    p25 = io_read_byte(0x25);
    p20 = io_read_byte(0x20);
    p24 = io_read_byte(0x24);
#if defined(__WATCOMC__)
    sh_irq_restore(flags);
#endif
    /* Under CLI, IRR (0x20) is stable between consecutive reads. Even when
     * IMR == 0xFF (all IRQs masked), a real PIC's IRR (0x20) is != 0xFF while
     * an unmapped bus floats 0xFF on both 0x20/0x21. */
    if (p25 == imr && p24 == p20 && (imr != 0xFFu || p20 != 0xFFu))
        return 1;
    return 0;
}

/*--- /C=07  C&T 82C281/282/283 (386SX) -------------------------------------*/
static void c07_bits(int region, unsigned char *rr, int *rb,
                     unsigned char *wr, int *wb, unsigned char *er, int *eb)
{
    *rr = 0xFF; *rb = 0; *wr = 0xFF; *wb = 0;
    if (region < 8) { *er = 0x12; *eb = region; }
    else            { *er = 0x13; *eb = 4 + (region - 8); }
}
static const shadow_desc_t d_c07 = { 0x22, 0x24, 0, 0, 0, 0, 0, c07_bits };
static int c07_probe(void)
{
    unsigned char r11;
    if (pic_port24_aliased()) return 0;
    r11 = legacy_read_reg(0x22, 0x24, 0x11);
    if (r11 == 0xFF) return 0;             /* floating bus */
    return (r11 & 0x08) ? 0 : 1;
}
static int c07_shadow_set(int r, int m) { return generic_shadow_set(&d_c07, r, m); }
static int c07_shadow_get(int r)        { return generic_shadow_get(&d_c07, r); }

const chipset_ops_t ops_ct_82c28x = {
    "C&T 82C28x (386SX)", "C&T", "B", 56,
    c07_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    12, c07_shadow_get, c07_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_2224, reg_write_2224,
    0, 0x22, 0x24
};

/*--- /C=08  OPTi 82C496 (386DX/486) ----------------------------------------
 * Detect: reg 0x32 bit3 clear. Force-open 0x33=0xFF, 0x34=0xF0 -> enable reg
 * 0x33 = C/D per-16K (r0-7), reg 0x34 HIGH nibble = E (r8-11). WP 64K in the
 * 0x32-0x35 bank [INFERRED] left untouched. Shadowing D/E tears a top-of-RAM
 * remap (loses 256K ext) - a whole-chip effect, not modelled per region.       */
static void c08_bits(int region, unsigned char *rr, int *rb,
                     unsigned char *wr, int *wb, unsigned char *er, int *eb)
{
    *rr = 0xFF; *rb = 0; *wr = 0xFF; *wb = 0;
    if (region < 8) { *er = 0x33; *eb = region; }
    else            { *er = 0x34; *eb = 4 + (region - 8); }
}
static const shadow_desc_t d_c08 = { 0x22, 0x24, 0, 0, 0, 0, 0, c08_bits };
static int c08_probe(void)
{
    unsigned char r32;
    if (pic_port24_aliased()) return 0;
    r32 = legacy_read_reg(0x22, 0x24, 0x32);
    if (r32 == 0xFF) return 0;
    return (r32 & 0x08) ? 0 : 1;
}
static int c08_shadow_set(int r, int m)
{
    int rc = generic_shadow_set(&d_c08, r, m);
    /* Shadowing D/E on OPTi 82C496 tears down a 256 KB top-of-RAM remap:
     * report reclaimed KB so the stub deducts it from boot_ext_kb_v! */
    if (rc == HAL_OK && r >= 4 && (m == SHADOW_RW || m == SHADOW_RO)) {
        if (g_remp384_reclaimed_kb < 256u) g_remp384_reclaimed_kb = 256u;
    }
    return rc;
}
static int c08_shadow_get(int r)        { return generic_shadow_get(&d_c08, r); }

const chipset_ops_t ops_opti_82c496 = {
    "OPTi 82C496", "OPTi", "B", 54,
    c08_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    12, c08_shadow_get, c08_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_2224, reg_write_2224,
    0, 0x22, 0x24
};

/*--- /C=09  OPTi 82C391/493 (386DX/486) ------------------------------------
 * Detect: reg 0x26 bit6 clear. Force-open 0x23=0xFF -> enable reg 0x23 = per-16K
 * (C/D, r0-7). E-region bits live in the 0x22/0x26 control pair [INFERRED] -> we
 * model only the CONFIRMED C/D window (8 regions). WP 64K [INFERRED] untouched.  */
static void c09_bits(int region, unsigned char *rr, int *rb,
                     unsigned char *wr, int *wb, unsigned char *er, int *eb)
{
    *rr = 0xFF; *rb = 0; *wr = 0xFF; *wb = 0;
    *er = 0x23; *eb = region;                      /* C/D per-16K */
}
static const shadow_desc_t d_c09 = { 0x22, 0x24, 0, 0, 0, 0, 0, c09_bits };
static int c09_probe(void)
{
    unsigned char r26;
    if (pic_port24_aliased()) return 0;
    r26 = legacy_read_reg(0x22, 0x24, 0x26);
    if (r26 == 0xFF) return 0;
    return (r26 & 0x40) ? 0 : 1;
}
static int c09_shadow_set(int r, int m) { return generic_shadow_set(&d_c09, r, m); }
static int c09_shadow_get(int r)        { return generic_shadow_get(&d_c09, r); }

const chipset_ops_t ops_opti_82c391 = {
    "OPTi 82C391/493", "OPTi", "B", 52,
    c09_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    8, c09_shadow_get, c09_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_2224, reg_write_2224,
    0, 0x22, 0x24
};

/*--- /C=14  SiS 82C382/482 (386DX/486) -------------------------------------
 * Detect: reg 0x15 bit6 clear (structural - weak, ordered last). Force-open
 * 0x12=0xFF, 0x15=0x1F -> enable reg 0x12 = C/D per-16K (r0-7), reg 0x15 low
 * bits = E (r8-11). WP folded into reg 0x11 [INFERRED] left untouched.          */
static void c14_bits(int region, unsigned char *rr, int *rb,
                     unsigned char *wr, int *wb, unsigned char *er, int *eb)
{
    *rr = 0xFF; *rb = 0; *wr = 0xFF; *wb = 0;
    if (region < 8) { *er = 0x12; *eb = region; }
    else            { *er = 0x15; *eb = region - 8; }   /* E in 0x15 low bits */
}
static const shadow_desc_t d_c14 = { 0x22, 0x24, 0, 0, 0, 0, 0, c14_bits };
static int c14_probe(void)
{
    unsigned char r15;
    if (pic_port24_aliased()) return 0;
    r15 = legacy_read_reg(0x22, 0x24, 0x15);
    if (r15 == 0xFF) return 0;
    return (r15 & 0x40) ? 0 : 1;
}
static int c14_shadow_set(int r, int m) { return generic_shadow_set(&d_c14, r, m); }
static int c14_shadow_get(int r)        { return generic_shadow_get(&d_c14, r); }

const chipset_ops_t ops_sis_82c382 = {
    "SiS 82C382/482", "SiS", "B", 50,
    c14_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    12, c14_shadow_get, c14_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_2224, reg_write_2224,
    0, 0x22, 0x24
};

/*============================================================================
 * Class C: 0xEC index / 0xED data  (VLSI SCAMP/TOPCAT + SUNTAC)
 *
 * The highest-value new family - three 286/386SX-class chipsets behind one new
 * port pair, split by a reg-0 signature. Detection is CONFIRMED and strong. The
 * shadow ENCODINGS are heavily INFERRED (SCAMP/TOPCAT pack 2 bits/segment; the
 * real driver also drives an out-of-band global-WP toggle via out 0xFB/0xF9 that
 * we do NOT touch), so provisioning here is best-effort and VERIFY-gated: if the
 * guessed map is wrong it yields 0 UMBs, never corruption. reg_read/write via a
 * dedicated 0xEC/0xED helper.
 *============================================================================*/

static int reg_read_ecED(int reg)
{
    if (reg < 0 || reg > 0xFF) return -1;
    return legacy_read_reg(0xEC, 0xED, (unsigned char)reg);
}
static int reg_write_ecED(int reg, int val)
{
    if (reg < 0 || reg > 0xFF || val < 0 || val > 0xFF) return HAL_ERR_PARAM;
    legacy_write_reg(0xEC, 0xED, (unsigned char)reg, (unsigned char)val);
    return HAL_OK;
}

/*--- 2-bit-per-16K packed shadow map (VLSI SCAMP/TOPCAT + Zymos) --------------
 * regions 0-3 live in base_reg (2 bits each), regions 4-7 in base_reg+1, ...
 * field_base = the chip's segment index of C0000, so the provisioner's C0000-based
 * region 0 maps to the right packed field (SCAMP/TOPCAT number A/B first).
 *
 * The 2-bit field SEMANTICS differ by chip (`enc`):
 *  - P2_ENC_WRRD (SCAMP/TOPCAT): bit(2k)=write-to-shadow, bit(2k+1)=read-from-shadow.
 *    CONFIRMED against 86Box's boot-tested `src/chipset/scamp.c`
 *    (`scamp_mem_update_state`, MEM_FLAG_WRITE=0x01/READ=0x02): field 3=RI|WI (R/W
 *    shadow), 2=RI|WE (read shadow, write external = RO), 1=RE|WI (read ROM = NOT a
 *    usable UMB), 0=RE|WE (disabled). SCAMP CAXS=0x0f etc. Earlier this file INFERRED
 *    {bit=map, bit+1=WP} from UMB_DRVR and wrote RW=0b01 -- which on real SCAMP is
 *    read-from-ROM (a dead UMB). Corrected 2026-07-05.
 *  - P2_ENC_MAPWP (Zymos /C=11, still INFERRED from UMB_DRVR): bit(2k)=map/enable,
 *    bit(2k+1)=write-protect. RW=map only (0b01), RO=map+WP (0b11). No 86Box model
 *    to check against, so its historical encoding is preserved untouched.
 * The global 0xFB/0xF9 WP arm/release burst gesture is skipped (VERIFY-gated).     */
#define P2_ENC_MAPWP  0   /* bit=map/enable, bit+1=write-protect  (Zymos, INFERRED)      */
#define P2_ENC_WRRD   1   /* bit=write-internal, bit+1=read-internal (SCAMP/TOPCAT, 86Box) */
typedef struct { unsigned int idx, data; unsigned char base_reg, field_base, enc; } packed2_desc_t;

static int packed2_set(const packed2_desc_t *p, int region, int mode)
{
    int field = p->field_base + region;
    unsigned char reg = (unsigned char)(p->base_reg + (field >> 2));
    int sh = (field & 3) * 2;
    unsigned char v = legacy_read_reg(p->idx, p->data, reg);
    unsigned char f;                           /* the 2-bit field value to store */
    if (p->enc == P2_ENC_WRRD) {               /* bit0=write-int, bit1=read-int */
        if      (mode == SHADOW_RW)       f = 3;   /* read + write shadow            */
        else if (mode == SHADOW_RO)       f = 2;   /* read shadow, write external    */
        else if (mode == SHADOW_DISABLED) f = 0;
        else return HAL_ERR_PARAM;
    } else {                                   /* bit0=map, bit1=WP (legacy INFERRED) */
        if      (mode == SHADOW_RW)       f = 1;   /* map, no WP                     */
        else if (mode == SHADOW_RO)       f = 3;   /* map + WP                       */
        else if (mode == SHADOW_DISABLED) f = 0;
        else return HAL_ERR_PARAM;
    }
    v &= (unsigned char)~(3u << sh);
    v |= (unsigned char)((f & 3u) << sh);
    legacy_write_reg(p->idx, p->data, reg, v);
    return HAL_OK;
}
static int packed2_get(const packed2_desc_t *p, int region)
{
    int field = p->field_base + region;
    unsigned char reg = (unsigned char)(p->base_reg + (field >> 2));
    int sh = (field & 3) * 2;
    unsigned char v = legacy_read_reg(p->idx, p->data, reg);
    unsigned char f = (unsigned char)((v >> sh) & 3);
    if (p->enc == P2_ENC_WRRD) {               /* bit1=read-int gates readability */
        if (!(f & 2)) return SHADOW_DISABLED;      /* not read-internal -> dead      */
        return (f & 1) ? SHADOW_RW : SHADOW_RO;    /* + write-int?                   */
    }
    if (!(f & 1)) return SHADOW_DISABLED;          /* legacy: map bit clear          */
    return (f & 2) ? SHADOW_RO : SHADOW_RW;        /* WP bit                         */
}

/* C0000 = field 4 on SCAMP (A/B occupy the first 4 32K fields), field 8 on TOPCAT
 * (16K-uniform, A/B = 8 fields). Both restricted to the CONFIRMED 16K C/D window
 * (8 regions C0000-DFFFF); E/F is 32K and excluded [INFERRED base, VERIFY-gated].
 *
 * TOPCAT 'A'-revision DMA restriction (UMB_DRVR /C=13, disasm ~0x281b/0x2a19):
 * the reference lets ONLY 'A'-revision VL82C32x parts (reg 0x00 high nibble >= 0xF0
 * or bit1 set) additionally shadow A0000-BFFFF and the F0000-F7FFF boot page; the
 * non-'A' silicon is barred from those regions to avoid a DMA limitation there.
 * Our C/D-only window is STRICTER than that gate on every revision -- we never
 * offer A/B/F to any TOPCAT part -- so the non-'A' DMA restriction is enforced by
 * construction, and the eventual DMA-reachability gate (dma_probe.c) is a second
 * net for the C/D window itself. No revision check is needed while we stay C/D. */
static const packed2_desc_t d_scamp  = { 0xEC, 0xED, 0x0E, 4, P2_ENC_WRRD };
static const packed2_desc_t d_topcat = { 0xEC, 0xED, 0x0F, 8, P2_ENC_WRRD };

/* CFG_RAMMAP (0x03) bit4 REMP384 is a GLOBAL gate on SCAMP/TOPCAT: while set, the
 * top 384 KB of DRAM is remapped to extended memory and ALL C0000-DFFFF shadowing
 * is forced external, so the per-16K R/W fields have no effect. Clearing bit4
 * reclaims that DRAM as the shadow/UMB region (the QEMM/386MAX trade-off: 384 KB
 * moves from extended to UMBs). PROVEN on 86Box VLSI SCAMP (cmdsl386sx25, 2026-07-06,
 * scampwr.exe): with REMP384 set, enabling 0x0F/0x10 leaves C/D reading open-bus FF;
 * clearing 0x03 bit4 first makes D0000/C800 genuine R/W RAM (w55->55, wAA->AA).
 * Idempotent (no-op once cleared), so done on every RW/RO enable; the write/read-back
 * VERIFY is still the backstop if a part ignores it. */
#define SCAMP_RAMMAP   0x03
#define SCAMP_REMP384  0x10
static void scamp_ungate_remap(void)
{
    unsigned char v = legacy_read_reg(0xEC, 0xED, SCAMP_RAMMAP);
    if (v & SCAMP_REMP384)
    if (v & SCAMP_REMP384) {
        legacy_write_reg(0xEC, 0xED, SCAMP_RAMMAP, (unsigned char)(v & ~SCAMP_REMP384));
        g_remp384_reclaimed_kb = 384u;     /* notify stub to deduct 384 KB from ext_mem! */
    }
}

static int c12_probe(void)
{
    unsigned char r0 = legacy_read_reg(0xEC, 0xED, 0x00);
    if (r0 == 0xFF) return 0;
    return ((r0 & 0xF8) == 0xD0) ? 1 : 0;      /* SCAMP signature */
}
static int c12_shadow_set(int r, int m)
{
    if (m == SHADOW_RW || m == SHADOW_RO) scamp_ungate_remap();
    return packed2_set(&d_scamp, r, m);
}
static int c12_shadow_get(int r)        { return packed2_get(&d_scamp, r); }

/* NOTE: SCAMP 0xEC/0xED index 0x0E is ABAXS (A0000-BFFFF VGA shadow access)!
 * Writing an inferred NC size to 0x0E remaps VGA graphics RAM to shadow DRAM
 * and blacks out video. SCAMP is a cacheless 286/386SX chipset -> nc_count = 0. */
const chipset_ops_t ops_vlsi_scamp = {
    "VLSI SCAMP (VL82C31x)", "VLSI", "B", 64,
    c12_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    8, c12_shadow_get, c12_shadow_set,     /* C/D 16K window (C0000-DFFFF) */
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_ecED, reg_write_ecED,
    0, 0xEC, 0xED
};

static int c13_probe(void)
{
    unsigned char r0 = legacy_read_reg(0xEC, 0xED, 0x00);
    if (r0 == 0xFF) return 0;
    return ((r0 & 0xEC) == 0xE0) ? 1 : 0;      /* TOPCAT signature (distinct from SCAMP) */
}
static int c13_shadow_set(int r, int m)
{
    if (m == SHADOW_RW || m == SHADOW_RO) scamp_ungate_remap();   /* same RAMMAP gate */
    return packed2_set(&d_topcat, r, m);
}
static int c13_shadow_get(int r)        { return packed2_get(&d_topcat, r); }

const chipset_ops_t ops_vlsi_topcat = {
    "VLSI TOPCAT (VL82C32x)", "VLSI", "B", 62,
    c13_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    8, c13_shadow_get, c13_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_ecED, reg_write_ecED,
    0, 0xEC, 0xED
};

/*--- SUNTAC ST62C241/251 (/C=15) -------------------------------------------
 * Detect: reg0 == 0x12 (241) or 0x20 (251), AND reg 0x06 bits1,2 clear (chip in
 * extended-memory mode, not EMS - the handler refuses EMS mode). Master shadow
 * enable = reg 0x06 bit0. Per-16K write-protect map: reg 0x0a (C0000-CFFFF,
 * r0-3) / 0x0b (D0000-DFFFF, r4-7); a CLEAR protect bit = R/W. The full page-map
 * (regs 0x10-0x17, 0x30/0x38 seed) is NOT reprogrammed here - INFERRED and
 * VERIFY-gated; we set the master bit + clear/set the protect bit. 8 regions
 * C0000-DFFFF (E/F need the remap-teardown path we don't model).               */
static int c15_probe(void)
{
    unsigned char r0 = legacy_read_reg(0xEC, 0xED, 0x00);
    unsigned char r6;
    if (r0 != 0x12 && r0 != 0x20) return 0;
    r6 = legacy_read_reg(0xEC, 0xED, 0x06);
    return (r6 & 0x06) ? 0 : 1;                /* refuse EMS/expanded mode */
}
static int c15_shadow_set(int region, int mode)
{
    unsigned char wp_reg, v;
    int wp_bit;
    if (region < 0 || region >= 8) return HAL_ERR_PARAM;
    if (mode != SHADOW_DISABLED && mode != SHADOW_RO && mode != SHADOW_RW)
        return HAL_ERR_PARAM;
    wp_reg = (region < 4) ? 0x0A : 0x0B;
    wp_bit = region & 3;
    /* master enable (reg 0x06 bit0) + write-protect map (0x0A/0x0B) */
    v = legacy_read_reg(0xEC, 0xED, wp_reg);
    if (mode == SHADOW_RW) v &= (unsigned char)~(1u << wp_bit);
    else                   v |= (unsigned char)(1u << wp_bit);
    legacy_write_reg(0xEC, 0xED, wp_reg, v);

    v = legacy_read_reg(0xEC, 0xED, 0x06);
    if (mode == SHADOW_DISABLED) {
        /* If all 8 C/D regions are now write-protected (no active UMBs), clear
         * master shadow enable bit 0 so rolled-back blocks stay fully off. */
        if ((legacy_read_reg(0xEC, 0xED, 0x0A) & 0x0Fu) == 0x0Fu &&
            (legacy_read_reg(0xEC, 0xED, 0x0B) & 0x0Fu) == 0x0Fu) {
            v &= (unsigned char)~0x01u;
            legacy_write_reg(0xEC, 0xED, 0x06, v);
        }
    } else {
        v |= 0x01;
        legacy_write_reg(0xEC, 0xED, 0x06, v);
    }
    return HAL_OK;
}
static int c15_shadow_get(int region)
{
    unsigned char v;
    int wp_bit;
    if (region < 0 || region >= 8) return HAL_ERR_PARAM;
    if (!(legacy_read_reg(0xEC, 0xED, 0x06) & 0x01)) return SHADOW_DISABLED;
    v = legacy_read_reg(0xEC, 0xED, (region < 4) ? 0x0A : 0x0B);
    wp_bit = region & 3;
    return ((v >> wp_bit) & 1) ? SHADOW_RO : SHADOW_RW;
}

const chipset_ops_t ops_suntac_st62c24x = {
    "SUNTAC ST62C24x", "SUNTAC", "B", 60,
    c15_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    8, c15_shadow_get, c15_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_ecED, reg_write_ecED,
    0, 0xEC, 0xED
};

/*============================================================================
 * Class A stragglers: Forex (mixed granularity + global open) and Zymos
 * (2-bit packed + config-lock), both on 0x22/0x23.
 *============================================================================*/

/*--- /C=03  Forex FRX36C300 (386DX) ----------------------------------------
 * Detect: reg 0x09 {b7=1,b6=1,b5=0} i.e. (reg09 & 0xE0) == 0xC0 (rejects 0xFF).
 * Enable reg 0x0B: six 32K segments C0000-EFFFF (region>>1 -> bit0..5) + one 64K
 * F0000 (bit6). Protection is GLOBAL R/W (no per-region WP). ROM decode is freed
 * by a global open (reg 0x09 |= 0x30) done in the thunk before enabling. 16
 * regions. Relocation/ext-mem loss is a whole-chip effect, not modelled.        */
static void c03_bits(int region, unsigned char *rr, int *rb,
                     unsigned char *wr, int *wb, unsigned char *er, int *eb)
{
    *rr = 0xFF; *rb = 0; *wr = 0xFF; *wb = 0;
    *er = 0x0B;
    *eb = (region < 12) ? (region >> 1) : 6;    /* 32K C-E, 64K F -> bit6 */
}
static const shadow_desc_t d_c03 = { 0x22, 0x23, 0, 0, 0, 0, 0, c03_bits };
static int c03_probe(void)
{
    unsigned char r9 = legacy_read_reg(0x22, 0x23, 0x09);
    if (r9 == 0xFF) return 0;
    return ((r9 & 0xE0) == 0xC0) ? 1 : 0;
}
static int c03_shadow_set(int r, int m)
{
    if (m != SHADOW_DISABLED) {                 /* global ROM-shadow open (reg09 bits4,5) */
        unsigned char r9 = legacy_read_reg(0x22, 0x23, 0x09);
        legacy_write_reg(0x22, 0x23, 0x09, (unsigned char)(r9 | 0x30));
    }
    return generic_shadow_set(&d_c03, r, m);
}
static int c03_shadow_get(int r) { return generic_shadow_get(&d_c03, r); }

/*--- Forex FRX36C300 non-cacheable BOUNDARY (reg 0x15, 1 MB units): everything
 * ABOVE the boundary is non-cacheable. Same boundary model as SCAT but Forex
 * counts in 1 MB units (cache-kit NCCONFIG.C config_nc_boundary). Base must be
 * 1 MB aligned -- so this engages only when the XDMABUF reserve happens to be
 * 1 MB-aligned; otherwise it no-ops (best-effort). INFERRED + real-iron-gated.
 * ops-level only (auto-reserve NC is SCAMP-specific in dma_nc.c). */
#define FOREX_NC_BOUNDARY  0x15
static int forex_nc_write(int idx, unsigned long base_kb, unsigned long size_kb)
{
    unsigned long units = base_kb >> 10;           /* 1 MB units (/1024 KB) */
    (void) size_kb;
    if (idx != 0) return HAL_ERR_PARAM;
    if (base_kb & 1023UL) return HAL_ERR_PARAM;    /* 1 MB aligned */
    if (units == 0UL || units > 255UL) return HAL_ERR_PARAM;
    reg_write_2223(FOREX_NC_BOUNDARY, (int) units);
    return HAL_OK;
}
static int forex_nc_clear(int idx)
{
    if (idx != 0) return HAL_ERR_PARAM;
    reg_write_2223(FOREX_NC_BOUNDARY, 0xFF);       /* boundary at max -> NC off */
    return HAL_OK;
}
static int forex_nc_read(int idx, nc_region_t *r)
{
    int v;
    if (idx != 0 || r == 0) return HAL_ERR_PARAM;
    v = reg_read_2223(FOREX_NC_BOUNDARY);
    if (v < 0) return HAL_ERR_UNSUP;
    r->base_kb = (unsigned long) (v & 0xFF) << 10;
    r->size_kb = 0UL;
    r->active  = (unsigned char) ((v & 0xFF) != 0xFF && (v & 0xFF) != 0);
    return HAL_OK;
}

const chipset_ops_t ops_forex_frx36c300 = {
    "Forex FRX36C300", "Forex", "B", 50,
    c03_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    1, 0, 255UL * 1024, forex_nc_read, forex_nc_write, forex_nc_clear,  /* boundary NC @0x15; gran=0: 1 MB doesn't fit the KB byte, forex_nc_write enforces 1 MB align */
    16, c03_shadow_get, c03_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_2223, reg_write_2223,
    0, 0x22, 0x23
};

/*--- /C=11  Zymos/ELT e88C311/411 (386DX/486) ------------------------------
 * 0x22/0x23 transport, but shadow+WP are packed 2-bit-per-16K in regs 0x42-0x45
 * (same shape as SCAMP, base 0x42), bracketed by a config-lock: reg 0x10 = 0x00
 * unlocks, 0x01 locks. Detect: reg 0x46 low nibble is a remap-config field whose
 * valid values exclude {1,2,3,5}; reject 0xFF (weak signature -> ordered last).
 * A0000-BFFFF is always remapped away (unusable). 16 regions C0000-FFFFF.        */
static const packed2_desc_t d_zymos = { 0x22, 0x23, 0x42, 0, P2_ENC_MAPWP };
static int c11_probe(void)
{
    /* The driver trusts the user's /C=11; reg46 nibble 0 is a "valid" value for
     * it but also matches an empty 0x22/0x23 bus, so for AUTO-detect we also
     * reject reg46 == 0x00 [INFERRED strengthening]. Ordered LAST on 0x22/0x23. */
    unsigned char r46 = legacy_read_reg(0x22, 0x23, 0x46);
    unsigned char n;
    if (r46 == 0xFF || r46 == 0x00) return 0;
    n = (unsigned char)(r46 & 0x0F);
    if (n == 1 || n == 2 || n == 3 || n == 5) return 0;
    return 1;
}
static int c11_shadow_set(int r, int m)
{
    int rc;
    legacy_write_reg(0x22, 0x23, 0x10, 0x00);   /* unlock config */
    rc = packed2_set(&d_zymos, r, m);
    legacy_write_reg(0x22, 0x23, 0x10, 0x01);   /* re-lock */
    return rc;
}
static int c11_shadow_get(int r) { return packed2_get(&d_zymos, r); }

const chipset_ops_t ops_zymos_e88c311 = {
    "Zymos e88C311/411", "Zymos", "I", 44,
    c11_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    16, c11_shadow_get, c11_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, reg_read_2223, reg_write_2223,
    0, 0x22, 0x23
};

/*--- /C=02  VLSI VL82C201/202/203/204 (286 / 386SX) ---------------------------
 * ONE 16-bit config register behind port 0x9F, reached by the VLSI "write the
 * byte 8 times to arm" gate (vl20x_read16/write16). AH = shadow-enable per 64K
 * segment (bit0=A0000 .. bit5=F0000); AL = per-64K write-protect (bit set = R/W,
 * clear = protected/RO). No DRAM relocation -- the motherboard A-F RAM is never
 * stolen, so extended memory is unaffected. RE of UMB_DRVR /C=02 handler
 * 0x13E0-0x14DA (helpers 0x13A8 write / 0x13C4 read); see
 * docs/re/umbdrvr-chipsets/c02-vlsi-vl82c20x.md. HOST-GOLDEN ONLY -- no 86Box
 * VL82C20x model exists, so this trusts the driver RE and is validated against
 * the register-level host sim (cksim port 0x9F), not live silicon.
 *
 * Granularity is 64K, coarser than our 16K region API: we expose the C/D window
 * (8 regions) and fold each region onto its 64K segment (C0000->bit2, D0000->bit3).
 * Setting any 16K region in a 64K therefore shadows the whole 64K -- the driver's
 * own DOC warns of exactly this, advising exclusion of a 64K's non-ROM half.      */
static int c02_seg(int region) { return 2 + (region >> 2); }   /* C0000->bit2, D0000->bit3 */

/* Two 8-bit config regs behind port 0x9F: RER (read/shadow-enable) then WPR
 * (write-protect). Access 9 = RER, access 10 = WPR; the first 8 are don't-care.
 * VLSI's own VEMM.ASM uses UNIFORM accesses (all IN to read, all OUT to write) --
 * we match that (real-hardware safe) rather than mixing writes-to-arm then reads.
 * Returns/takes (RER<<8)|WPR. UMB_DRVR helpers 0x13C4 (read) / 0x13A8 (write). */
static unsigned int vl20x_read16(void)
{
    int i; unsigned char rer, wpr;
#if defined(__WATCOMC__)
    unsigned int flags = sh_irq_save_cli();
#endif
    for (i = 0; i < 8; i++) (void)io_read_byte(0x9F);   /* 8 don't-care IN = arm */
    rer = io_read_byte(0x9F);                           /* access 9  = RER */
    wpr = io_read_byte(0x9F);                           /* access 10 = WPR */
#if defined(__WATCOMC__)
    sh_irq_restore(flags);
#endif
    return ((unsigned int)rer << 8) | wpr;
}
static void vl20x_write16(unsigned int ax)
{
    int i;
#if defined(__WATCOMC__)
    unsigned int flags = sh_irq_save_cli();
#endif
    for (i = 0; i < 8; i++) io_write_byte(0x9F, (unsigned char)(ax & 0xFFu));   /* 8 arm OUT */
    io_write_byte(0x9F, (unsigned char)((ax >> 8) & 0xFFu));                    /* access 9  = RER */
    io_write_byte(0x9F, (unsigned char)(ax & 0xFFu));                           /* access 10 = WPR */
#if defined(__WATCOMC__)
    sh_irq_restore(flags);
#endif
}

static int c02_probe(void)
{
    unsigned int ax = vl20x_read16();              /* AH,AL power-on config = the signature */
    if ((unsigned char)(ax >> 8) != (unsigned char)ax) return 0;  /* AH == AL           */
    if (ax & 0x0303u) return 0;                    /* bits 1,0 clear in each byte         */
    if ((ax & 0xC0C0u) != 0xC0C0u) return 0;       /* bits 7,6 set in each byte           */
    return 1;
}
static int c02_shadow_set(int region, int mode)
{
    unsigned int ax; unsigned char en, wp; int seg;
    if (region < 0 || region >= 8) return HAL_ERR_PARAM;
    if (mode != SHADOW_DISABLED && mode != SHADOW_RO && mode != SHADOW_RW)
        return HAL_ERR_PARAM;
    seg = c02_seg(region);
    ax  = vl20x_read16();
    en  = (unsigned char)(ax >> 8);
    wp  = (unsigned char)ax;
    if (mode == SHADOW_DISABLED) {
        en &= (unsigned char)~(1u << seg);         /* drop RER (shadow read) enable       */
    } else {
        en |= (unsigned char)(1u << seg);          /* RER: enable shadow read for this 64K */
        /* WPR polarity (VL82C202 databook Table 2): bit SET = write-PROTECTED,
         * CLEAR = writeable. So R/W clears the bit, RO sets it. */
        if (mode == SHADOW_RW) wp &= (unsigned char)~(1u << seg);     /* WPR clear = R/W    */
        else                   wp |= (unsigned char)(1u << seg);      /* WPR set  = protect */
    }
    vl20x_write16(((unsigned int)en << 8) | wp);   /* AH first -> RER, AL second -> WPR */
    return HAL_OK;
}
static int c02_shadow_get(int region)
{
    unsigned int ax; int seg;
    if (region < 0 || region >= 8) return HAL_ERR_PARAM;
    seg = c02_seg(region);
    ax  = vl20x_read16();
    if (!(((ax >> 8) >> seg) & 1u)) return SHADOW_DISABLED;   /* RER (AH) bit clear        */
    return ((ax >> seg) & 1u) ? SHADOW_RO : SHADOW_RW;        /* WPR (AL) set = protected  */
}
/* reg 0 = AH (enable byte), reg 1 = AL (WP byte) -- diagnostic parity only. */
static int c02_reg_read(int reg)
{
    unsigned int ax = vl20x_read16();
    return (reg == 0) ? (int)((ax >> 8) & 0xFF) : (int)(ax & 0xFF);
}
static int c02_reg_write(int reg, int val)
{
    unsigned int ax = vl20x_read16();
    if (reg == 0) ax = (unsigned int)(((unsigned int)(val & 0xFF) << 8) | (ax & 0xFF));
    else          ax = (unsigned int)((ax & 0xFF00) | (unsigned int)(val & 0xFF));
    vl20x_write16(ax);
    return HAL_OK;
}

const chipset_ops_t ops_vlsi_vl82c20x = {
    "VLSI VL82C20x", "VLSI", "B", 45,
    c02_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    8, c02_shadow_get, c02_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    2, 0x00, c02_reg_read, c02_reg_write,   /* single 16-bit reg exposed as AH/AL */
    0, 0x9F, 0x9F
};

/*--- /C=10  OPTi 82C682 (386DX / 486WB, EISA) ---------------------------------
 * EISA nibble-paired port bank 0xC36-0xC3F: 10 ports, each latching one 4-bit
 * region-state nibble. Region r's nibble sits at port 0xC36+r (config byte b's
 * low nibble at 0xC36+2b, high nibble at 0xC37+2b -- so consecutive regions land
 * on consecutive ports). Nibble states, RE of UMB_DRVR /C=10 handler 0x212e-
 * 0x226e (docs/re/umbdrvr-chipsets/c10-82c682.md). Per-block 4-bit field
 * (OPTi-386/486WB EISA Databook, 82C682 MCC 2.3, CONFIRMED): bit0=RE (read from
 * DRAM), bit1=WE (write-enable), bit2=CE (cacheable), bit3=ROM (ROMCS decode,
 * inhibits DRAM read). So 0x3=RE+WE=R/W shadow, 0x1=RE-only=read-only shadow,
 * 0x8=ROM=disabled. 16K granularity C0000-DFFFF; the E0000/F0000 64K blocks
 * (nibbles 8,9) are left to BIOS. No DRAM relocation -> no extended-memory
 * penalty. The register bank is 10 independent 4-bit ports (databook), one per
 * block. No 86Box 82C682 model exists; encoding is now datasheet-CONFIRMED. */
#define C10_DIS  0x8   /* ROM=1: DRAM read inhibited (shadow disabled)         */
#define C10_RO   0x1   /* RE only: read shadow from DRAM, writes not enabled   */
#define C10_RW   0x3   /* RE+WE: read/write shadow (a usable UMB)              */
static void c10_read5(unsigned char *b)
{
    int i;
    for (i = 0; i < 5; i++)
        b[i] = (unsigned char)((io_read_byte(0xC36 + 2*i) & 0x0F)
                            | ((io_read_byte(0xC37 + 2*i) & 0x0F) << 4));
}
static int c10_probe(void)
{
    unsigned char b[5]; int i;
    if (!ck_eisa_present()) return 0;   /* EISA-only: never poke 0xC36-0xC3F on a non-EISA box */
    c10_read5(b);
    /* 0x2138: word[b1]&0x4444==0, word[b3]&0x0444==0 (bit2 clear in those nibbles) */
    if ((((unsigned int)b[1]) | ((unsigned int)b[2] << 8)) & 0x4444u) return 0;
    if ((((unsigned int)b[3]) | ((unsigned int)b[4] << 8)) & 0x0444u) return 0;
    /* 0x214e nibble walk: every region nibble must have bit1 set (present/valid) */
    for (i = 0; i < 10; i++) {
        unsigned char nib = (i & 1) ? (b[i >> 1] >> 4) : (b[i >> 1] & 0x0F);
        if (!(nib & 0x2)) return 0;
    }
    return 1;
}
static int c10_shadow_set(int region, int mode)
{
    unsigned char nib;
    if (region < 0 || region >= 8) return HAL_ERR_PARAM;
    switch (mode) {
        case SHADOW_DISABLED: nib = C10_DIS; break;
        case SHADOW_RO:       nib = C10_RO;  break;
        case SHADOW_RW:       nib = C10_RW;  break;
        default: return HAL_ERR_PARAM;
    }
    io_write_byte(0xC36 + region, nib);      /* region r's own nibble port */
    return HAL_OK;
}
static int c10_shadow_get(int region)
{
    unsigned char nib;
    if (region < 0 || region >= 8) return HAL_ERR_PARAM;
    nib = (unsigned char)(io_read_byte(0xC36 + region) & 0x0F);
    if ((nib & 0x8) || !(nib & 0x1)) return SHADOW_DISABLED;  /* ROM set, or read not enabled */
    return (nib & 0x2) ? SHADOW_RW : SHADOW_RO;               /* bit1 = write-enable */
}
/* diagnostic parity: regs 0..4 = the 5 config bytes (lo+hi nibble reassembled). */
static int c10_reg_read(int reg)
{
    if (reg < 0 || reg >= 5) return 0;
    return (io_read_byte(0xC36 + 2*reg) & 0x0F) | ((io_read_byte(0xC37 + 2*reg) & 0x0F) << 4);
}
static int c10_reg_write(int reg, int val)
{
    if (reg < 0 || reg >= 5) return HAL_ERR_PARAM;
    io_write_byte(0xC36 + 2*reg, (unsigned char)(val & 0x0F));
    io_write_byte(0xC37 + 2*reg, (unsigned char)((val >> 4) & 0x0F));
    return HAL_OK;
}

const chipset_ops_t ops_opti_82c682 = {
    "OPTi 82C682", "OPTi", "B", 42,
    c10_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    8, c10_shadow_get, c10_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    5, 0x00, c10_reg_read, c10_reg_write,   /* 5 config bytes at 0xC36..0xC3F */
    0, 0xC36, 0xC37
};

/*--- /C=17  SiS 85C310 (386DX) ------------------------------------------------
 * Shadow config via index 0x83 (OUT 0x22,0x83) then TWO contiguous accesses to
 * port 0x23 = Register 00, Register 01 (auto-advance). CONFIRMED by the SiS 85C310
 * databook Rev 1.1 (pp.1-5/1-6/1-10..1-14) AND 86Box sis_85c310.c:
 *   Reg00 bit0 (0x01) = C000 shadow enable; bit1 (0x02) = GLOBAL write-enable;
 *   bit3 (0x08) = 128K mode (extends the video shadow to D0000-DFFFF).
 *   Reg01 bit6 (0x40) = GLOBAL read-enable.
 * Protection is GLOBAL, granularity COARSE (C=64K, C+D=128K -- NO per-16K bitmap;
 * the driver's "16k" is its /M= exclusion granularity, not the hardware enable).
 * We expose the C/D 8-region window: regions 0-3 (C) need bit0, regions 4-7 (D)
 * need bit0+bit3; read/write enable are GLOBAL so the last set wins for all shadow.
 * Every access is wrapped by 3 reads of port 0x822 (refresh off) / 3 reads (on).
 * There is NO port 0x92 (0x92 in the driver is A20, not config -- earlier RE
 * misattribution, corrected via the databook). See c17-opti-85c310.md.
 * Detection has no chip-ID (databook documents none) -> best-effort + VERIFY-gated. */
#define SIS_R0_CEN   0x01   /* Reg00 bit0: C000 shadow enable            */
#define SIS_R0_WREN  0x02   /* Reg00 bit1: GLOBAL shadow write-enable    */
#define SIS_R0_128K  0x08   /* Reg00 bit3: 128K mode (adds D0000-DFFFF)  */
#define SIS_R1_RDEN  0x40   /* Reg01 bit6: GLOBAL shadow read-enable     */

static void c17_refresh(void)
{ (void)io_read_byte(0x822); (void)io_read_byte(0x822); (void)io_read_byte(0x822); }
static void c17_read2(unsigned char *r0, unsigned char *r1)
{
#if defined(__WATCOMC__)
    unsigned int flags = sh_irq_save_cli();
#endif
    c17_refresh();
    io_write_byte(0x22, 0x83);
    *r0 = io_read_byte(0x23);      /* Register 00 */
    *r1 = io_read_byte(0x23);      /* Register 01 */
    c17_refresh();
#if defined(__WATCOMC__)
    sh_irq_restore(flags);
#endif
}
static void c17_write2(unsigned char r0, unsigned char r1)
{
#if defined(__WATCOMC__)
    unsigned int flags = sh_irq_save_cli();
#endif
    c17_refresh();
    io_write_byte(0x22, 0x83);
    io_write_byte(0x23, r0);       /* Register 00 */
    io_write_byte(0x23, r1);       /* Register 01 */
    c17_refresh();
#if defined(__WATCOMC__)
    sh_irq_restore(flags);
#endif
}
static int c17_probe(void)
{
    unsigned char r0, r1;
    if (legacy_read_reg(0x22, 0x23, 0x03) & 0x40) return 0;   /* reg03 bit6 set = locked/absent */
    c17_read2(&r0, &r1);
    if (r0 == 0xFF && r1 == 0xFF) return 0;                   /* config window floats -> absent */
    return 1;
}
static int c17_shadow_set(int region, int mode)
{
    unsigned char r0, r1;
    if (region < 0 || region >= 8) return HAL_ERR_PARAM;
    if (mode != SHADOW_DISABLED && mode != SHADOW_RO && mode != SHADOW_RW)
        return HAL_ERR_PARAM;
    c17_read2(&r0, &r1);
    if (mode == SHADOW_DISABLED) {
        if (region < 4) r0 &= (unsigned char)~SIS_R0_CEN;    /* drop C (coarse: also drops D) */
        else            r0 &= (unsigned char)~SIS_R0_128K;   /* drop the 128K D extension     */
    } else {
        r0 |= SIS_R0_CEN;                                    /* enable C shadow               */
        if (region >= 4) r0 |= SIS_R0_128K;                  /* extend to 128K for D          */
        r1 |= SIS_R1_RDEN;                                   /* GLOBAL read-enable            */
        if (mode == SHADOW_RW) r0 |= SIS_R0_WREN;            /* GLOBAL write-enable           */
        else                   r0 &= (unsigned char)~SIS_R0_WREN;   /* GLOBAL write-protect    */
    }
    c17_write2(r0, r1);
    return HAL_OK;
}
static int c17_shadow_get(int region)
{
    unsigned char r0, r1; int en;
    if (region < 0 || region >= 8) return HAL_ERR_PARAM;
    c17_read2(&r0, &r1);
    en = (region < 4) ? (r0 & SIS_R0_CEN)
                      : ((r0 & SIS_R0_CEN) && (r0 & SIS_R0_128K));
    if (!en || !(r1 & SIS_R1_RDEN)) return SHADOW_DISABLED;
    return (r0 & SIS_R0_WREN) ? SHADOW_RW : SHADOW_RO;        /* GLOBAL write-enable */
}
/* diagnostic parity: reg 0 = Reg00, reg 1 = Reg01. */
static int c17_reg_read(int reg)
{
    unsigned char r0, r1;
    c17_read2(&r0, &r1);
    return (reg == 0) ? r0 : (reg == 1) ? r1 : 0;
}
static int c17_reg_write(int reg, int val)
{
    unsigned char r0, r1;
    c17_read2(&r0, &r1);
    if      (reg == 0) r0 = (unsigned char)val;
    else if (reg == 1) r1 = (unsigned char)val;
    else return HAL_ERR_PARAM;
    c17_write2(r0, r1);
    return HAL_OK;
}

const chipset_ops_t ops_sis_85c310 = {
    "SiS 85C310", "SiS", "D", 40,
    c17_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    8, c17_shadow_get, c17_shadow_set,
    generic_port92_a20_get, generic_port92_a20_set,
    2, 0x00, c17_reg_read, c17_reg_write,   /* Reg00 / Reg01 via the 0x83 window */
    0, 0x22, 0x23
};

/*============================================================================
 * Class F (16-bit WORD bus): TI TACT83442 / TACT83000 "Tiger" (386SX/DX/486)
 *
 * The only /C= chipset with an ADDRESS-MAPPED 16-bit config space instead of a
 * byte index/data pair: a 16-bit register ADDRESS is written to port 0x26, then a
 * 16-bit data word is transferred on port 0x24. TWO independent witnesses agree on
 * the model - UMB_DRVR.SYS 5.22 /C=16 handler AND the Mylex MTI386 v6.08 OEM BIOS
 * (full trace in docs/re/umbdrvr-chipsets/c16-ti-tact83442.md).
 *
 * Memory = a page-descriptor array in the chip's config space. Every 0x80XX number
 * is a 16K page id = phys_addr >> 14:
 *   - descriptor SLOT address = 0x8000 | (phys >> 14)              (selects a window)
 *   - descriptor VALUE        = 0 (unmapped) | 0x8000(present) | source_page
 * We identity-map each UMA window (source = target) so the DRAM physically under the
 * hole backs it. Writability is a SEPARATE axis: protection reg 0x0006, one bit per
 * 16K page, CLEAR = writable. Power-on is 0 (all writable), so a mapped page is R/W
 * unless we set its protect bit (RO). reg 0x0002 bit15 = remap-active (top-384K DRAM
 * stolen to extended memory); like SCAMP's REMP384 it must be cleared for the A-F
 * shadow to decode to DRAM, so we clear it on enable (idempotent), reclaiming that
 * 384K as UMBs (the QEMM/386MAX trade-off).
 *
 * CONFIRMED (x2 witnesses, offset-cited): transport, register map (0x0000 ID /
 * 0x0002 shadow-ctrl / 0x0006-7 protection / 0x00FF I/O base), descriptor encoding
 * (present bit | page id). INFERRED: the exact protect-bit ORDER within 0x0006, and
 * that bit15 of 0x0002 is the whole remap gate. NO emulator models TACT83000, so
 * this is HOST-GOLDEN + real-iron-gated (no live-silicon validation like SCAMP had);
 * mm_claim_umb's write/read-back VERIFY is the backstop for the inferred bits, so a
 * wrong map fails SAFE (0 UMBs) rather than dangerously. CHIP-opt-in like the rest.
 *============================================================================*/
#define TACT_ADDR_PORT  0x26      /* 16-bit register ADDRESS latch              */
#define TACT_DATA_PORT  0x24      /* 16-bit data                                */
#define TACT_R_ID       0x0000    /* signature: (v & 0x0FFF) == 0               */
#define TACT_R_SHCTL    0x0002    /* master shadow-control; bit15 = remap-active */
#define TACT_R_PROT     0x0006    /* per-16K write-protect (CLEAR bit = writable) */
#define TACT_R_PROT2    0x0007
#define TACT_R_IOBASE   0x00FF    /* I/O-base relocation (default low byte 0x24) */
#define TACT_DESC_BASE  0x8000u   /* page-descriptor slot base                  */
#define TACT_PRESENT    0x8000u   /* descriptor/remap bit15                      */
#define TACT_C0_PAGE    0x30u     /* C0000 >> 14 (16K page id of C0000)         */

static unsigned int tact_read16(unsigned int addr)
{
    unsigned int v;
#if defined(__WATCOMC__)
    unsigned int flags = sh_irq_save_cli();
#endif
    io_write_word(TACT_ADDR_PORT, addr);
    v = io_read_word(TACT_DATA_PORT);
#if defined(__WATCOMC__)
    sh_irq_restore(flags);
#endif
    return v;
}
static void tact_write16(unsigned int addr, unsigned int val)
{
#if defined(__WATCOMC__)
    unsigned int flags = sh_irq_save_cli();
#endif
    io_write_word(TACT_ADDR_PORT, addr);
    io_write_word(TACT_DATA_PORT, val);
#if defined(__WATCOMC__)
    sh_irq_restore(flags);
#endif
}

/* 16K page id (phys>>14) of our C0000-based region (0..11 = C0000-EFFFF). */
static unsigned int tact_page(int region) { return TACT_C0_PAGE + (unsigned int)region; }

/* Clear the global remap gate so the A-F window decodes to DRAM (the SCAMP-REMP384
 * analogue). Idempotent; verify-gated. */
static void tact_ungate_remap(void)
{
    unsigned int v = tact_read16(TACT_R_SHCTL);
    if (v & TACT_PRESENT) {
        tact_write16(TACT_R_SHCTL, v & ~TACT_PRESENT);
        g_remp384_reclaimed_kb = 384u;
    }
}

static int c16_probe(void)
{
    unsigned int id, iob, r6, r7;
    if (pic_port24_aliased()) return 0;
    id = tact_read16(TACT_R_ID);
    if (id == 0xFFFFu) return 0;                     /* floating word bus            */
    if (id & 0x0FFFu)  return 0;                     /* CONFIRMED: reg0 low 12 bits 0 */
    iob = tact_read16(TACT_R_IOBASE);
    if ((iob & 0x00FFu) != 0x0024u) return 0;        /* I/O-base / ID low byte == 0x24 */
    r6 = tact_read16(TACT_R_PROT);
    r7 = tact_read16(TACT_R_PROT2);
    if ((r6 & 0x5555u) || (r7 & 0x5555u)) return 0;  /* CONFIRMED protect-word test   */
    return 1;
}

static int c16_shadow_set(int region, int mode)
{
    unsigned int slot, prot;
    if (region < 0 || region >= 12) return HAL_ERR_PARAM;
    if (mode != SHADOW_DISABLED && mode != SHADOW_RO && mode != SHADOW_RW)
        return HAL_ERR_PARAM;
    slot = TACT_DESC_BASE | tact_page(region);
    if (mode == SHADOW_DISABLED) {
        tact_write16(slot, 0);                       /* unmap the window             */
        return HAL_OK;
    }
    tact_ungate_remap();                             /* recover A-F DRAM for shadow  */
    tact_write16(slot, TACT_PRESENT | tact_page(region));   /* present, identity map */
    prot = tact_read16(TACT_R_PROT);                 /* CLEAR bit = R/W, SET = RO    */
    if (mode == SHADOW_RW) prot &= (unsigned int)~(1u << region);
    else                   prot |= (unsigned int)(1u << region);
    tact_write16(TACT_R_PROT, prot);
    return HAL_OK;
}

static int c16_shadow_get(int region)
{
    unsigned int slot, d, prot;
    if (region < 0 || region >= 12) return HAL_ERR_PARAM;
    slot = TACT_DESC_BASE | tact_page(region);
    d = tact_read16(slot);
    if (!(d & TACT_PRESENT)) return SHADOW_DISABLED;
    prot = tact_read16(TACT_R_PROT);
    return (prot & (1u << region)) ? SHADOW_RO : SHADOW_RW;
}

/* diagnostic parity: regs 0..15 = config words 0x0000-0x000F on the word bus. */
static int c16_reg_read(int reg)
{
    if (reg < 0 || reg > 0x0F) return -1;
    return (int)tact_read16((unsigned int)reg);
}
static int c16_reg_write(int reg, int val)
{
    if (reg < 0 || reg > 0x0F) return HAL_ERR_PARAM;
    tact_write16((unsigned int)reg, (unsigned int)(val & 0xFFFF));
    return HAL_OK;
}

const chipset_ops_t ops_ti_tact83442 = {
    "TI TACT83442 (Tiger)", "TI", "F", 48,
    c16_probe,
    shadow_cache_stub, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    12, c16_shadow_get, c16_shadow_set,        /* C0000-EFFFF, 16K x 12 */
    generic_port92_a20_get, generic_port92_a20_set,
    16, 0x00, c16_reg_read, c16_reg_write,     /* config words 0x00-0x0F (diagnostic) */
    0, 0x26, 0x24
};
