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
 *============================================================================*/

/*--- /C=07  C&T 82C281/282/283 (386SX) -------------------------------------
 * Detect: reg 0x11 bit3 clear. Force-open 0x12=0xFF, 0x13=0xF0 -> enable reg
 * 0x12 = C/D per-16K (r0-7), reg 0x13 HIGH nibble = E (r8-11 -> bit 4+(r-8)),
 * active high. WP reg 0x11 per-64K + bit7 remap [INFERRED] left untouched.      */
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
    unsigned char r11 = legacy_read_reg(0x22, 0x24, 0x11);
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
    unsigned char r32 = legacy_read_reg(0x22, 0x24, 0x32);
    if (r32 == 0xFF) return 0;
    return (r32 & 0x08) ? 0 : 1;
}
static int c08_shadow_set(int r, int m) { return generic_shadow_set(&d_c08, r, m); }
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
    unsigned char r26 = legacy_read_reg(0x22, 0x24, 0x26);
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
    unsigned char r15 = legacy_read_reg(0x22, 0x24, 0x15);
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
