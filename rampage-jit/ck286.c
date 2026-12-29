/*============================================================================
 * ck286.c - 286-era chipset implementations (lifted from cache-kit CK_LEGAC.C)
 *
 * Only the chipsets that run on an 80286: C&T CS8221 (NEAT), C&T 82C235 (SCAT),
 * Headland HT12/HT101/HT102, VLSI VL82C100/VL82C311. Detection, A20 control,
 * chipset cache enable, and the documented register layout are kept verbatim.
 * NEAT and SCAT have REAL shadow/UMB ops (shadow_set drives their shadow-RAM
 * enable registers to present R/W UMBs); the remaining chipsets keep info-only
 * shadow stubs (documented register locations noted for a future write side).
 *
 * All use the legacy 0x22/0x23 index/data ports.
 *============================================================================*/

#include "ck_hal.h"

#define LEGACY_INDEX_PORT   0x22
#define LEGACY_DATA_PORT    0x23

/*--- shared legacy register helpers (lifted) -------------------------------*/

static unsigned char legacy_read_default(unsigned char reg)
{
    return legacy_read_22_23(reg);
}

static void legacy_write_default(unsigned char reg, unsigned char val)
{
    legacy_write_22_23(reg, val);
}

#ifndef CHIP_MIN
static int legacy_reg_read(int reg)
{
    if (reg < 0 || reg > 0xFF) return -1;
    return legacy_read_default((unsigned char)reg);
}

static int legacy_reg_write(int reg, int val)
{
    if (reg < 0 || reg > 0xFF || val < 0 || val > 0xFF) return HAL_ERR_PARAM;
    legacy_write_default((unsigned char)reg, (unsigned char)val);
    return HAL_OK;
}
#endif

/*============================================================================
 * C&T CS8221 (NEAT) - 286.  A20 in RB12 (0x6F) GA20 bit (bit1, inverted:
 * clear = A20 enabled). The old "control reg 0x1D" was cache-kit lore.
 *
 * Shadow/ROM control (verified: CS8221 databook + 86Box neat.c) - the cache-kit
 * comment claiming 0x19-0x1B was WRONG; the real registers are:
 *   RB1 (0x65): per-64K ROM enable  (bits 0-3 = F,E,D,C; 0 = ROM enabled)
 *             + per-64K write-protect(bits 4-7 = F,E,D,C; 1 = read-only)
 *   RB4 (0x68): per-16K shadow ENABLE, C0000-DFFFF (bit0=C0000 .. bit7=DC000)
 *   RB5 (0x69): per-16K shadow ENABLE, E0000-FFFFF (bit0=E0000 .. bit7=FC000)
 * => 16 controllable 16K blocks span C0000-FFFFF (regions 0..15).
 * ROMCS has priority: a block is RAM only if its RB1 ROM bit = 1 AND its
 * RB4/RB5 enable bit = 1.
 *
 * Prerequisites (assumed already set by BIOS; not touched here): the 384K
 * "640K-1M hole" DRAM must be present and relocated (RB7 bit6 / RB2 bit7) to
 * back the shadow blocks, and the active EMS page frame (if any) must not
 * overlap blocks used as UMBs. For an RO shadow the caller must copy ROM->RAM
 * before enabling; an RW UMB needs no copy (scratch RAM).
 *============================================================================*/

#define NEAT_RB12_MISC      0x6F    /* RB12 "misc" reg; bit1 (GA20) gates A20 */
#define NEAT_A20_BIT        0x02    /* GA20: SET = A20 masked, CLEAR = A20 enabled */

#define NEAT_RB1_ROMCFG     0x65    /* ROM enable + write-protect, per 64K seg */
#define NEAT_RB4_SHEN_CD    0x68    /* shadow enable, C0000-DFFFF, per 16K     */
#define NEAT_RB5_SHEN_EF    0x69    /* shadow enable, E0000-FFFFF, per 16K     */
#define NEAT_SHADOW_REGIONS 16      /* 16K blocks across C0000-FFFFF           */

/*
 * NEAT detection, verified against the real CS8221 register model (86Box
 * neat.c): port 0x22 is a readable index latch and the data port (0x23) only
 * decodes indices 0x60-0x6E (out-of-window reads float to 0xFF). The earlier
 * 0x1D/0x19 heuristic was wrong - those indices are outside NEAT's window, so
 * every read returned 0xFF and detection silently failed on real hardware.
 * (It only "passed" against the host register-file sim, which answered any
 * index.) We now identify the chip non-destructively by:
 *   1. round-tripping two distinct index values through 0x22, and
 *   2. confirming the data port answers in-window but floats out-of-window.
 */
static int neat_probe(void)
{
    unsigned char a, b, win_in, win_out;

    io_write_byte(LEGACY_INDEX_PORT, 0x65);
    a = io_read_byte(LEGACY_INDEX_PORT);
    io_write_byte(LEGACY_INDEX_PORT, 0x6A);
    b = io_read_byte(LEGACY_INDEX_PORT);
    if (a != 0x65 || b != 0x6A)
        return 0;                       /* no index latch -> not an index/data chipset */

    io_write_byte(LEGACY_INDEX_PORT, 0x10);             /* outside NEAT 0x60-0x6E window */
    win_out = io_read_byte(LEGACY_DATA_PORT);
    io_write_byte(LEGACY_INDEX_PORT, NEAT_RB4_SHEN_CD); /* 0x68, inside the window       */
    win_in  = io_read_byte(LEGACY_DATA_PORT);

    return (win_out == 0xFF && win_in != 0xFF);
}

#ifndef CHIP_MIN
static int neat_a20_get(void)
{
    /* A20 is enabled when the GA20 gate bit is CLEAR (RB12; cf. 86Box neat.c
     * mem_a20_alt = !(val & RB12_GA20)). */
    return (legacy_read_default(NEAT_RB12_MISC) & NEAT_A20_BIT) ? 0 : 1;
}

static int neat_a20_set(int enable)
{
    unsigned char val = legacy_read_default(NEAT_RB12_MISC);
    if (enable) val &= ~NEAT_A20_BIT;   /* clear GA20 to enable A20 */
    else        val |=  NEAT_A20_BIT;   /* set GA20 to mask A20      */
    legacy_write_default(NEAT_RB12_MISC, val);
    return HAL_OK;
}

/* 286 chipsets have no CPU L2 cache to control: report "enabled". */
static int neat_cache_get(void) { return CACHE_ENABLED; }
#endif

/* Map a 16K shadow region (0 = C0000, 4 = D0000, 8 = E0000, 12 = F0000) to its
 * RB1 ROM/WP bits (per 64K segment) and RB4/RB5 enable bit (per 16K). */
static void neat_shadow_bits(int region, int *rom_bit, int *wp_bit,
                             unsigned char *en_reg, int *en_bit)
{
    int g  = region >> 2;                 /* 0=C,1=D,2=E,3=F */
    *rom_bit = 3 - g;                      /* RB1 ROM-enable bit (0=ROM on)  */
    *wp_bit  = 7 - g;                      /* RB1 write-protect bit (1=RO)   */
    if (region < 8) { *en_reg = NEAT_RB4_SHEN_CD; *en_bit = region;     }
    else            { *en_reg = NEAT_RB5_SHEN_EF; *en_bit = region - 8; }
}

static int neat_shadow_set(int region, int mode)
{
    int rom_bit, wp_bit, en_bit;
    unsigned char en_reg, rb1, en;

    if (region < 0 || region >= NEAT_SHADOW_REGIONS) return HAL_ERR_PARAM;
    neat_shadow_bits(region, &rom_bit, &wp_bit, &en_reg, &en_bit);

    rb1 = legacy_read_default(NEAT_RB1_ROMCFG);   /* read-modify-write: keep */
    en  = legacy_read_default(en_reg);            /* other blocks' bits intact */

    switch (mode) {
    case SHADOW_DISABLED:                          /* ROM visible */
        rb1 &= (unsigned char)~(1 << rom_bit);     /* ROM enabled (0)  */
        en  &= (unsigned char)~(1 << en_bit);      /* shadow disabled  */
        break;
    case SHADOW_RO:                                /* read-only RAM copy */
        rb1 |= (unsigned char)(1 << rom_bit);      /* ROM disabled (1) */
        rb1 |= (unsigned char)(1 << wp_bit);       /* write-protect (1) */
        en  |= (unsigned char)(1 << en_bit);       /* shadow enabled    */
        break;
    case SHADOW_RW:                                /* read-write UMB */
        rb1 |= (unsigned char)(1 << rom_bit);      /* ROM disabled (1) */
        rb1 &= (unsigned char)~(1 << wp_bit);      /* writable (0)      */
        en  |= (unsigned char)(1 << en_bit);       /* shadow enabled    */
        break;
    default:
        return HAL_ERR_PARAM;
    }

    legacy_write_default(NEAT_RB1_ROMCFG, rb1);
    legacy_write_default(en_reg, en);
    return HAL_OK;
}

#ifndef CHIP_MIN
static int neat_shadow_get(int region)
{
    int rom_bit, wp_bit, en_bit;
    unsigned char en_reg, rb1, en;

    if (region < 0 || region >= NEAT_SHADOW_REGIONS) return HAL_ERR_PARAM;
    neat_shadow_bits(region, &rom_bit, &wp_bit, &en_reg, &en_bit);

    rb1 = legacy_read_default(NEAT_RB1_ROMCFG);
    en  = legacy_read_default(en_reg);

    /* RAM only if shadow enabled AND ROM disabled (ROMCS priority). */
    if (!(en & (1 << en_bit)) || !(rb1 & (1 << rom_bit)))
        return SHADOW_DISABLED;
    return (rb1 & (1 << wp_bit)) ? SHADOW_RO : SHADOW_RW;
}
#endif

const chipset_ops_t ops_ct_neat = {
#ifdef CHIP_MIN
    0, 0, 0, 0, neat_probe, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    NEAT_SHADOW_REGIONS, 0, neat_shadow_set, 0, 0, 0, 0, 0, 0, 0, 0, 0
#else
    "C&T CS8221 (NEAT)", "C&T", "B", 72,
    neat_probe,
    neat_cache_get, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    NEAT_SHADOW_REGIONS, neat_shadow_get, neat_shadow_set,  /* real shadow/UMB! */
    neat_a20_get, neat_a20_set,                             /* direct A20 control */
    32, 0x00, legacy_reg_read, legacy_reg_write,
    0, LEGACY_INDEX_PORT, LEGACY_DATA_PORT                  /* controllable now */
#endif
};

/*============================================================================
 * C&T 82C235 (SCAT) / 82C836 (SCATsx) - 286/386SX.  Version/ID at reg 0x40
 * (82C235 = 01/04, SCATsx = 13; verified on live 86Box); cache enable reg 0x14 bit0.
 *
 * Shadow/ROM control (verified: 82C836 datasheet + 86Box scat.c) - the SCAT
 * family splits what NEAT packs into RB1 across three ICR registers, all via
 * the 0x22/0x23 index/data pair:
 *   0x48 SCAT_ROM_ENABLE     : per-32K ROMCS enable, C0000-FFFFF
 *                              (bit0=C0000..bit7=F8000; 1 = ROM asserted).
 *   0x49 SCAT_RAM_WRITE_PROT : per-32K write-protect; leave 0 for a R/W UMB, 1
 *                              for an RO shadow. [layout CONFIRMED vs SCATEMM.SYS
 *                              RE 2026-07-05, docs/re/vendor-tsr/scatemm-scat.md;
 *                              the vendor EMS driver never *writes* 0x49.]
 *   0x4B SCAT_SHEN_CD        : per-16K shadow ENABLE, C0000-DFFFF
 *                              (bit0=C0000..bit7=DC000).
 *   0x4C SCAT_SHEN_EF        : per-16K shadow ENABLE, E0000-FFFFF
 *                              (bit0=E0000..bit7=FC000).
 * (0x4A shadow-enables A0000-BFFFF = video, excluded from UMB regions -- CONFIRMED
 *  as shadow-enable-1 of three in SCATEMM's 0x48..0x53 index table @0x6331.)
 * (0x4E EXTENDED_BOUNDARY is BIOS-SETUP-programmed and SCATEMM only READS it; it is
 *  NOT on the shadow-writability path -- proven by 86Box scatwr.exe on deskmaster286
 *  @4MB, 2026-07-05: shadow-enable + 0x4D nibble>=4 gives a R/W block with 0x4E=00.
 *  The #126 "read-only wall" was a NEAT-register test on a SCAT box, not a real wall.)
 * => 16 controllable 16K blocks span C0000-FFFFF (regions 0..15), the same
 * region convention as NEAT.  scat.c's shadow_state_update makes a block RAM
 * when its shadow-enable bit is set; for a contention-free UMB the ROM bit must
 * be CLEARED (opposite polarity to NEAT's RB1, where the bit is SET to disable
 * ROM) - matching the datasheet's "ICR 48H bit stays 0" UMB sequence.
 *
 * Prerequisite (assumed set by BIOS, not touched here): SCAT_DRAM_CONFIGURATION
 * (0x4D) low nibble must be >= 4 or scat.c force-disables shadow - a block that
 * fails to become RAM is caught by mm_claim_umb's write/read-back VERIFY.
 *============================================================================*/

#define CT_CACHE_REG        0x14
#define CT_CACHE_ENABLE     0x01

#define SCAT_VERSION        0x40    /* chip version/ID: plain 82C235 = 01/04, SX = 13 */
#define SCAT_ROM_ENABLE     0x48    /* per-32K ROMCS enable, C0000-FFFFF (1=ROM on) */
#define SCAT_RAM_WP         0x49    /* per-32K write-protect (1=RO) CONFIRMED SCATEMM */
#define SCAT_SHEN_CD        0x4B    /* per-16K shadow enable, C0000-DFFFF           */
#define SCAT_SHEN_EF        0x4C    /* per-16K shadow enable, E0000-FFFFF           */
#define SCAT_DRAM_CFG       0x4D    /* DRAM config; low nibble >= 4 gates shadow RAM */
#define SCAT_SHADOW_REGIONS 16      /* 16K blocks across C0000-FFFFF (region 0=C0000) */

#ifndef CHIP_MIN
static int ct_cache_get(void)
{
    return (legacy_read_default(CT_CACHE_REG) & CT_CACHE_ENABLE) ? CACHE_ENABLED : CACHE_DISABLED;
}

static int ct_cache_set(int enable)
{
    unsigned char val = legacy_read_default(CT_CACHE_REG);
    if (enable) val |= CT_CACHE_ENABLE;
    else        val &= ~CT_CACHE_ENABLE;
    legacy_write_default(CT_CACHE_REG, val);
    return HAL_OK;
}
#endif

/*
 * SCAT detection, corrected against the LIVE 86Box 82C235 (deskmaster286 dump:
 * 40=01 48=C0 4D=02) and scat.c. The old "0x17 == 0x11" was WRONG on real
 * silicon: SCAT has no chip-ID at 0x17, and unlike NEAT its port 0x22 is NOT a
 * readable index latch (scat_in has no `case 0x22` -> reads float 0xFF), so the
 * neat_probe latch round-trip cannot be reused. SCAT is identified by its
 * VERSION register (index 0x40, read via 0x22/0x23): plain 82C235 = 0x01 or
 * 0x04, SCATsx 82C236 = 0x13. On a non-C&T machine 0x23 floats to 0xFF; on NEAT
 * index 0x40 is outside its 0x60-0x6E data window and also floats -> both
 * rejected. Corroborate with the BIOS-programmed ROM-enable (0x48) being a real
 * (non-float) value so a stray 0x01 on a floating bus can't false-match.
 * (The earlier probe only "passed" against the cksim register file, which
 * answered index 0x17 -- the same host-sim trap neat_probe already documents.)
 */
static int ct_scat_probe(void)
{
    unsigned char ver;
    /* NB: do NOT gate on legacy_port_valid() here -- it probes index 0x00, which
     * is not a readable data register on SCAT (floats 0xFF), so it wrongly
     * rejected every real SCAT (confirmed on live 86Box: detection never ran).
     * The version+ROM-enable pair below is a sufficient, self-contained signature. */
    ver = legacy_read_default(SCAT_VERSION);            /* OUT 22h,40h ; IN 23h */
    if (ver != 0x01 && ver != 0x04 && ver != 0x13) return 0;
    return (legacy_read_default(SCAT_ROM_ENABLE) != 0xFF) ? 1 : 0;
}

/* Map a 16K region (0 = C0000, 4 = D0000, 8 = E0000, 12 = F0000) to its 0x48
 * ROM-enable bit + 0x49 write-protect bit (both per-32K = region>>1) and its
 * 0x4B/0x4C shadow-enable register + bit (per-16K). */
static void scat_shadow_bits(int region, int *rom_bit, int *wp_bit,
                             unsigned char *en_reg, int *en_bit)
{
    *rom_bit = region >> 1;                 /* 0x48: 2 regions (32K) share a bit  */
    *wp_bit  = region >> 1;                 /* 0x49: same per-32K granularity      */
    if (region < 8) { *en_reg = SCAT_SHEN_CD; *en_bit = region;     }  /* C0000-DFFFF */
    else            { *en_reg = SCAT_SHEN_EF; *en_bit = region - 8; }  /* E0000-FFFFF */
}

static int scat_shadow_set(int region, int mode)
{
    int rom_bit, wp_bit, en_bit;
    unsigned char en_reg, rom, wp, en;

    if (region < 0 || region >= SCAT_SHADOW_REGIONS) return HAL_ERR_PARAM;

    /* Shadow RAM is only writable when the DRAM configuration can back it: the
     * SCAT force-disables shadow (val=0) unless SCAT_DRAM_CFG (0x4D) low nibble
     * >= 4 -- confirmed vs 86Box scat.c shadow_state_update and PROVEN on live
     * deskmaster286 (0x4D=0x06 @4MB -> C0000-EFFFF all R/W; a low-DRAM 0x4D=0x02
     * gives read-only/absent shadow). Refuse to enable shadow the DRAM can't
     * back so we never hand out a non-writable "UMB"; DISABLED (revert) is always
     * allowed. The write/read-back VERIFY downstream is the backstop. */
    if (mode != SHADOW_DISABLED && (legacy_read_default(SCAT_DRAM_CFG) & 0x0F) < 4)
        return HAL_ERR_UNSUP;

    scat_shadow_bits(region, &rom_bit, &wp_bit, &en_reg, &en_bit);

    rom = legacy_read_default(SCAT_ROM_ENABLE);   /* read-modify-write: keep    */
    wp  = legacy_read_default(SCAT_RAM_WP);        /* other blocks' bits intact  */
    en  = legacy_read_default(en_reg);

    switch (mode) {
    case SHADOW_DISABLED:                          /* ROM visible again */
        en  &= (unsigned char)~(1 << en_bit);      /* shadow disabled (per-16K) */
        /* Only re-assert shared 32K ROMCS if the sibling 16K half is also off. */
        if (!(en & (unsigned char)(1 << (en_bit ^ 1))))
            rom |= (unsigned char)(1 << rom_bit);
        break;
    case SHADOW_RO:                                /* read-only RAM copy */
        rom &= (unsigned char)~(1 << rom_bit);     /* ROM off (0) -> no contention */
        wp  |= (unsigned char)(1 << wp_bit);       /* write-protect (1)  */
        en  |= (unsigned char)(1 << en_bit);       /* shadow enabled     */
        break;
    case SHADOW_RW:                                /* read-write UMB */
        rom &= (unsigned char)~(1 << rom_bit);     /* ROM off (0)        */
        wp  &= (unsigned char)~(1 << wp_bit);      /* writable (0)       */
        en  |= (unsigned char)(1 << en_bit);       /* shadow enabled     */
        break;
    default:
        return HAL_ERR_PARAM;
    }

    legacy_write_default(SCAT_ROM_ENABLE, rom);
    legacy_write_default(SCAT_RAM_WP, wp);
    legacy_write_default(en_reg, en);
    return HAL_OK;
}

#ifndef CHIP_MIN
static int scat_shadow_get(int region)
{
    int rom_bit, wp_bit, en_bit;
    unsigned char en_reg, wp, en;

    if (region < 0 || region >= SCAT_SHADOW_REGIONS) return HAL_ERR_PARAM;
    scat_shadow_bits(region, &rom_bit, &wp_bit, &en_reg, &en_bit);

    wp = legacy_read_default(SCAT_RAM_WP);
    en = legacy_read_default(en_reg);

    /* scat.c: a shadow-enabled block is internal RAM (our set always clears the
     * ROM bit with it, so there is no ROM/RAM contention state to disambiguate). */
    if (!(en & (1 << en_bit))) return SHADOW_DISABLED;
    return (wp & (1 << wp_bit)) ? SHADOW_RO : SHADOW_RW;
}

/*--- SCAT non-cacheable BOUNDARY (reg 0x1C, 64 KB units): everything ABOVE the
 * boundary is non-cacheable (a boundary model, not a base+size window like SCAMP).
 * Lifted from cache-kit NCCONFIG.C config_nc_boundary. The XDMABUF reserve sits at
 * the TOP of RAM, so boundary = its base marks exactly the buffer (and nothing
 * below it) NC. size_kb is unused (the region is open-ended above the boundary).
 * Base must be 64 KB aligned (cache-kit's constraint). INFERRED from cache-kit +
 * not software-verifiable -> host-golden + real-iron-gated, best-effort. Note: the
 * XDMABUF auto-reserve marks NC via the SCAMP-only resident dma_nc.c path, so this
 * ops-level SCAT NC lights up MM_CAP_NONCACHE / chip_nc_set but is not yet auto-
 * engaged at reserve time (would need SCAT detection resident). */
#define SCAT_NC_BOUNDARY  0x1C
static int scat_nc_write(int idx, unsigned long base_kb, unsigned long size_kb)
{
    unsigned long units = base_kb >> 6;            /* 64 KB units */
    (void) size_kb;                                /* boundary model: NC above base */
    if (idx != 0) return HAL_ERR_PARAM;
    if (base_kb & 63UL) return HAL_ERR_PARAM;      /* 64 KB aligned */
    if (units == 0UL || units > 255UL) return HAL_ERR_PARAM;
    legacy_write_default(SCAT_NC_BOUNDARY, (unsigned char) units);
    return HAL_OK;
}
static int scat_nc_clear(int idx)
{
    if (idx != 0) return HAL_ERR_PARAM;
    legacy_write_default(SCAT_NC_BOUNDARY, 0xFF);  /* boundary at max -> nothing above -> NC off */
    return HAL_OK;
}
static int scat_nc_read(int idx, nc_region_t *r)
{
    unsigned long units;
    if (idx != 0 || r == 0) return HAL_ERR_PARAM;
    units = (unsigned long) legacy_read_default(SCAT_NC_BOUNDARY);
    r->base_kb = units << 6;
    r->size_kb = 0UL;                              /* open-ended above the boundary */
    r->active  = (unsigned char) (units != 0xFF && units != 0UL);
    return HAL_OK;
}
#endif

const chipset_ops_t ops_ct_scat = {
#ifdef CHIP_MIN
    0, 0, 0, 0, ct_scat_probe, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    SCAT_SHADOW_REGIONS, 0, scat_shadow_set, 0, 0, 0, 0, 0, 0, 0, 0, 0
#else
    "C&T 82C235 (SCAT)", "C&T", "C", 55,
    ct_scat_probe,
    ct_cache_get, ct_cache_set, generic_invd_flush, 0,
    1, 64, 255UL * 64, scat_nc_read, scat_nc_write, scat_nc_clear,  /* boundary NC @0x1C */
    SCAT_SHADOW_REGIONS, scat_shadow_get, scat_shadow_set,  /* real shadow/UMB! */
    generic_port92_a20_get, generic_port92_a20_set,         /* SCAT: fast A20 via port 92 */
    32, 0x00, legacy_reg_read, legacy_reg_write,
    0, LEGACY_INDEX_PORT, LEGACY_DATA_PORT                  /* controllable now */
#endif
};

/*============================================================================
 * Headland HT12 - 286/386.  ID 0x1x at reg 0x17; cache reg 0x10 bit0;
 * shadow control 0x12-0x13 (documented; shadow_set not yet implemented).
 *============================================================================*/

#define HEADLAND_CACHE_REG      0x10
#define HEADLAND_CACHE_ENABLE   0x01

static int headland_ht12_probe(void)
{
    unsigned char id;
    if (!legacy_port_valid(LEGACY_INDEX_PORT, LEGACY_DATA_PORT)) return 0;
    id = legacy_read_default(0x17);
    return ((id & 0xF0) == 0x10) ? 1 : 0;
}

#ifndef CHIP_MIN
static int headland_cache_get(void)
{
    return (legacy_read_default(HEADLAND_CACHE_REG) & HEADLAND_CACHE_ENABLE) ? CACHE_ENABLED : CACHE_DISABLED;
}

static int headland_cache_set(int enable)
{
    unsigned char val = legacy_read_default(HEADLAND_CACHE_REG);
    if (enable) val |= HEADLAND_CACHE_ENABLE;
    else        val &= ~HEADLAND_CACHE_ENABLE;
    legacy_write_default(HEADLAND_CACHE_REG, val);
    return HAL_OK;
}
#endif

const chipset_ops_t ops_headland_ht12 = {
#ifdef CHIP_MIN
    0, 0, 0, 0, headland_ht12_probe, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
#else
    "Headland HT12", "Headland", "B", 72,
    headland_ht12_probe,
    headland_cache_get, headland_cache_set, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    0, hal_stub_unsupported_i, hal_stub_unsupported_ii,   /* shadow @0x12-0x13: TODO */
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, legacy_reg_read, legacy_reg_write,
    0, LEGACY_INDEX_PORT, LEGACY_DATA_PORT
#endif
};

/*============================================================================
 * Headland HT101 / HT102 - early 286 (info-only).  ID 0x0x / 0x2x at reg 0x17.
 *============================================================================*/

static int headland_ht101_probe(void)
{
    unsigned char id;
    if (!legacy_port_valid(LEGACY_INDEX_PORT, LEGACY_DATA_PORT)) return 0;
    id = legacy_read_default(0x17);
    return ((id & 0xF0) == 0x00 && id != 0x00) ? 1 : 0;
}

const chipset_ops_t ops_headland_ht101 = {
#ifdef CHIP_MIN
    0, 0, 0, 0, headland_ht101_probe, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0
#else
    "Headland HT101", "Headland", "I", 30,
    headland_ht101_probe,
    neat_cache_get, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    0, hal_stub_unsupported_i, hal_stub_unsupported_ii,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, legacy_reg_read, legacy_reg_write,
    1, LEGACY_INDEX_PORT, LEGACY_DATA_PORT
#endif
};

static int headland_ht102_probe(void)
{
    unsigned char id;
    if (!legacy_port_valid(LEGACY_INDEX_PORT, LEGACY_DATA_PORT)) return 0;
    id = legacy_read_default(0x17);
    return ((id & 0xF0) == 0x20) ? 1 : 0;
}

const chipset_ops_t ops_headland_ht102 = {
#ifdef CHIP_MIN
    0, 0, 0, 0, headland_ht102_probe, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0
#else
    "Headland HT102", "Headland", "I", 30,
    headland_ht102_probe,
    neat_cache_get, hal_stub_unsupported_i, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    0, hal_stub_unsupported_i, hal_stub_unsupported_ii,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, legacy_reg_read, legacy_reg_write,
    1, LEGACY_INDEX_PORT, LEGACY_DATA_PORT
#endif
};

/*============================================================================
 * VLSI VL82C100 (286) / VL82C311 (286/386).  ID reg 0xFF (0xAx/0xBx);
 * cache reg 0x12 bit0.
 *============================================================================*/

#define VLSI_ID_REG         0xFF
#define VLSI_CACHE_REG      0x12
#define VLSI_CACHE_ENABLE   0x01

#ifndef CHIP_MIN
static int vlsi_cache_get(void)
{
    return (legacy_read_default(VLSI_CACHE_REG) & VLSI_CACHE_ENABLE) ? CACHE_ENABLED : CACHE_DISABLED;
}

static int vlsi_cache_set(int enable)
{
    unsigned char val = legacy_read_default(VLSI_CACHE_REG);
    if (enable) val |= VLSI_CACHE_ENABLE;
    else        val &= ~VLSI_CACHE_ENABLE;
    legacy_write_default(VLSI_CACHE_REG, val);
    return HAL_OK;
}
#endif

static int vlsi_probe(void)
{
    unsigned char id;
    if (!legacy_port_valid(LEGACY_INDEX_PORT, LEGACY_DATA_PORT)) return 0;
    id = legacy_read_default(VLSI_ID_REG);
    return ((id & 0xF0) == 0xA0 || (id & 0xF0) == 0xB0) ? 1 : 0;
}

static int vlsi_311_probe(void)
{
    unsigned char id;
    if (!legacy_port_valid(LEGACY_INDEX_PORT, LEGACY_DATA_PORT)) return 0;
    id = legacy_read_default(VLSI_ID_REG);
    return ((id & 0xF0) == 0xB0) ? 1 : 0;   /* VL82C311: 0xBx */
}

const chipset_ops_t ops_vlsi_vl82c100 = {
#ifdef CHIP_MIN
    0, 0, 0, 0, vlsi_probe, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0
#else
    "VLSI VL82C100", "VLSI", "I", 30,
    vlsi_probe,
    vlsi_cache_get, vlsi_cache_set, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    0, hal_stub_unsupported_i, hal_stub_unsupported_ii,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, legacy_reg_read, legacy_reg_write,
    1, LEGACY_INDEX_PORT, LEGACY_DATA_PORT
#endif
};

const chipset_ops_t ops_vlsi_vl82c311 = {
#ifdef CHIP_MIN
    0, 0, 0, 0, vlsi_311_probe, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
#else
    "VLSI VL82C311", "VLSI", "B", 70,
    vlsi_311_probe,
    vlsi_cache_get, vlsi_cache_set, generic_invd_flush, 0,
    0, 0, 0, hal_stub_nc_read, hal_stub_unsupported_iull, hal_stub_unsupported_i,
    0, hal_stub_unsupported_i, hal_stub_unsupported_ii,
    generic_port92_a20_get, generic_port92_a20_set,
    32, 0x00, legacy_reg_read, legacy_reg_write,
    0, LEGACY_INDEX_PORT, LEGACY_DATA_PORT
#endif
};

/*============================================================================
 * Detection - probe order: most-specific ID first (VL82C311 before VL82C100,
 * HT12 before HT101/102), so a more-capable match wins.
 *============================================================================*/

#ifdef PCI_CHIP
#include "ck_pci.h"          /* ops_pci: PCI host-bridge shadow UMBs (PCI=1 build) */
#endif

static const chipset_ops_t *ck286_table[] = {
#ifdef PCI_CHIP
    /* PCI host-bridge shadow UMBs FIRST: matches via PCI BIOS INT 1Ah (or
     * 386+ 0xCF8 exact check) + exact Vendor:Device ID. MUST run BEFORE the
     * legacy 0x22/0x24 probes so Intel PIIX/ICH PCI boards (where port 0x24
     * aliases Master 8259A PIC port 0x20!) never touch 0x24 or issue ICW1! */
    &ops_pci,
#endif
    /* strong, specific signatures first (existing 286 chipsets) */
    &ops_ct_neat,
    &ops_ct_scat,
    &ops_headland_ht12,
    &ops_vlsi_vl82c311,
    &ops_vlsi_vl82c100,
    &ops_headland_ht102,
    &ops_headland_ht101,
    /* lifted UMB_DRVR chipsets (ck_shadow.c); strongest signatures earliest, the
     * structural-only detectors (OPTi/SiS) last so they can't pre-empt a specific
     * match. All VERIFY-gated + CHIP-opt-in. */
    &ops_ct_82c30x,      /* /C=04 reg09 bits2,3=0 && reg0D=0xFF (strong) */
    &ops_forex_frx36c300,/* /C=03 reg09 & 0xE0 == 0xC0                   */
    &ops_eteq_82c491,    /* /C=06 reg12 & 0x0A == 0x0A                   */
    &ops_ct_82c28x,      /* /C=07 reg11 bit3=0 (0x22/0x24)              */
    &ops_sis_85c401,     /* /C=18 reg00 bits7,6=0                        */
    &ops_opti_82c496,    /* /C=08 reg32 bit3=0 (structural)             */
    &ops_opti_82c391,    /* /C=09 reg26 bit6=0 (structural)             */
    &ops_sis_82c382,     /* /C=14 reg15 bit6=0 (structural, weakest)    */
    /* Class C: 0xEC/0xED (VLSI SCAMP/TOPCAT + SUNTAC) - own port, strong reg0
     * signatures; can't collide with the 0x22/0x2x probes above. */
    &ops_vlsi_scamp,     /* /C=12 reg0 & 0xF8 == 0xD0                   */
    &ops_vlsi_topcat,    /* /C=13 reg0 & 0xEC == 0xE0                   */
    &ops_suntac_st62c24x,/* /C=15 reg0 == 0x12|0x20 && reg6 bits1,2=0   */
    &ops_ti_tact83442,   /* /C=16 reg0&0x0FFF==0 && iobase&0xFF==0x24 && (r6|r7)&0x5555==0 */
    &ops_vlsi_vl82c20x,  /* /C=02 port 0x9F reg AH==AL & 0xC0C0 set & 0x0303 clr */
    &ops_opti_82c682,    /* /C=10 5 nibble-pairs, bit1 valid + 0x4444/0x0444 clr */
    &ops_zymos_e88c311,  /* /C=11 reg46 nibble not in {0,1,2,3,5,0xF}   */
    &ops_sis_85c310,     /* /C=17 reg03 b6=0 && idx-0x83 config window not floating */
    0
};

const chipset_ops_t *ck286_detect(void)
{
    int i;
    for (i = 0; ck286_table[i] != 0; i++) {
        if (ck286_table[i]->probe()) return ck286_table[i];
#ifdef PCI_CHIP
        /* If PCI bus is present and the host bridge was rejected/unlisted,
         * stop immediately -- NEVER fall through to legacy ISA 0x22/0x24 probes! */
        if (ck286_table[i] == &ops_pci && pci_was_rejected()) return 0;
#endif
    }
    return 0;
}
