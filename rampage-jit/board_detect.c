/*============================================================================
 * board_detect.c - Run-time recognition of a bank-switched EMS RAM board
 *
 * The tier-0 provider serves EMS only when a board is actually present, so INIT
 * must probe for one before committing the resident EMS image (see the
 * conditional-blob placement in xmmx86.asm). This module is the probe + the
 * selector; it is INIT-only logic (reclaimed) and reaches the hardware solely
 * through the io_read_byte/io_write_byte seam, so it is host-testable against a
 * simulated board (ck_io.c cksim_board_*).
 *
 * The probe is non-destructive: at INIT no window is mapped yet, and the probe
 * leaves window 0 unmapped on exit. It round-trips a value through the window-0
 * page register, so it only works on READABLE consecutive/high-offset boards
 * (EMS-5150T, PicoMEM, Above Board). Write-only boards (real Lo-tech 2MB,
 * readable=0) and the AST family read 0 here and would need a memory-based probe
 * -- write a page, map the frame, read it back through uma_read -- which is a
 * later refinement (the EMS-5150T, our emulated validation target, is readable).
 *============================================================================*/

#include "board.h"
#include "ck_hal.h"   /* io_read_byte / io_write_byte */
#if defined(__WATCOMC__)
#include <conio.h>
static void bd_outw(unsigned int port, unsigned int val) { outpw(port, val); }
#else
static void bd_outw(unsigned int port, unsigned int val) { io_write_word(port, val); }
#endif

/* All of board_detect.c is INIT-only: it runs at the stub's detect-thunk and
 * caches its result (ems_provider.c g_det) for the lazy seed, so it is placed in
 * the CODEINIT segment and reclaimed from the resident image after INIT. Nothing
 * here is on any run-time path. (No-op off-target; the host build ignores it.) */
#if defined(__WATCOMC__)
#pragma code_seg ( "EMS_INIT_TEXT", "CODEINIT" )
#endif

/* INIT-only /EXCLUDE= ranges so board_detect / frame probes / pin paths never
 * touch user-excluded adapter memory. */
#define BD_MAX_EXCL 4
static struct { unsigned int lo, hi; } g_bd_excl[BD_MAX_EXCL];
static unsigned char g_bd_excl_n = 0;

void bd_excl_clear(void) { g_bd_excl_n = 0; }

void bd_excl_add(unsigned int lo, unsigned int hi)
{
    if (g_bd_excl_n < BD_MAX_EXCL && lo < hi) {
        g_bd_excl[g_bd_excl_n].lo = lo;
        g_bd_excl[g_bd_excl_n].hi = hi;
        g_bd_excl_n++;
    }
}

int bd_frame_excluded(unsigned int frame_seg)
{
    unsigned int i, f_last;
    if (frame_seg < 0xA000u) return 0;
    f_last = (unsigned int)(frame_seg + 0x0FFFu);  /* inclusive end of 64 KB frame */
    for (i = 0; i < g_bd_excl_n; i++) {
        if (g_bd_excl[i].lo <= f_last && g_bd_excl[i].hi > frame_seg)
            return 1;
    }
    return 0;
}

/* The window-0 page-register port for a probeable family, or 0 if the family is
 * not probed by the readable round-trip method. Window 0 is `io_base` for both
 * the consecutive (base+W) and high-offset (base|(W<<14)) models. */
static unsigned int window0_port(const board_descriptor_t *bd)
{
    switch (bd->emitter) {
        case EMIT_CONSECUTIVE:
        case EMIT_HIGH_OFFSET:
            return bd->io_base;            /* window 0 */
        default:
            return 0;                      /* AST / index-data: not probed here */
    }
}

int bd_slot_eligible(const board_descriptor_t *bd, int tier)
{
    if (bd == 0) return 0;
    if (bd->slot_compat == BUS16_ONLY)
        return (tier >= 1);                /* a true 16-bit card needs an AT slot */
    return 1;                              /* BUS8 / BUS16_FALLBACK: any slot */
}

/* Kingston/82C631 add-in board presence probe (EMIT_KINGSTON_C631). Its 3-port
 * protocol differs from the single-register consecutive/high-offset families, so it
 * gets a dedicated probe modelled on KTCEMM.SYS: enable the mapper (base+5 |= 0xC0,
 * @0x1602), select logical map register 0, and round-trip 0x55 then 0xAA through the
 * page-low register (base+3) under a control value at base+4 -- the driver's own
 * register test (@0x62f6), which rejects a floating bus and stuck lines. Leaves the
 * register unmapped (physical page 0x3FF) on exit. INIT-only, I/O seam, host-testable. */
static int bd_probe_kingston(const board_descriptor_t *bd)
{
    unsigned int  base;
    unsigned char ctl;
    int           ok;

    if (bd == 0) return 0;
    base = bd->io_base;

    ctl = io_read_byte(base + 5);                    /* enable the mapper */
    io_write_byte(base + 5, (unsigned char)(ctl | 0xC0));

    io_write_byte(base + 2, 0x00);                   /* select logical map register 0 */
    io_write_byte(base + 4, 0x01);                   /* page-high/control = 1 */
    io_write_byte(base + 3, 0x55);                   /* page-low = 0x55 */
    ok = ((io_read_byte(base + 4) & 0x03) == 0x01) && (io_read_byte(base + 3) == 0x55);
    if (ok) {
        io_write_byte(base + 4, 0x02);
        io_write_byte(base + 3, 0xAA);
        ok = ((io_read_byte(base + 4) & 0x03) == 0x02) && (io_read_byte(base + 3) == 0xAA);
    }

    if (ok) {
        io_write_byte(base + 2, 0x00);               /* leave register 0 unmapped (page 0x3FF) */
        io_write_byte(base + 3, 0xFF);
        io_write_byte(base + 4, 0x03);
    } else {
        io_write_byte(base + 5, ctl);                /* restore original ctl on probe miss */
    }
    return ok;
}

static void bd_map_window0(const board_descriptor_t *bd, unsigned int page);

/* Program a prog_frame board's page frame at INIT (Everex EV-159 odd-port scheme).
 * The frame lives at 0xC4000 + (frame_val<<14); frame_val is a 3-bit value whose
 * bit W is bit 7 of the write to window W's ODD port (base+(W<<14)+1). To place the
 * frame at bd->frame_seg, derive frame_val = (frame_seg - 0xC400) >> 10 and drive
 * bit 7 of windows 0..2 accordingly. Write-only regs, fires ONCE at INIT (the frame
 * is a hardware latch); a no-op for fixed-frame boards, harmless on a machine with
 * no such board (writes hit open bus). */
void bd_program_frame(const board_descriptor_t *bd)
{
    unsigned int frame_val, w, base;

    if (bd == 0 || !bd->prog_frame || bd->frame_seg < 0xC400u) return;
    base      = bd->io_base;
    frame_val = (bd->frame_seg - 0xC400u) >> 10;       /* 0..7 -> C400..E000 */
    for (w = 0u; w < 3u; w++) {
        unsigned char v = (unsigned char)(((frame_val >> w) & 1u) ? 0x80u : 0x00u);
        io_write_byte((base | (w << 14)) | 1u, v);     /* window W odd port */
    }
}

/* C&T chipset config-register access (the 0x22 index / 0x23 data pair, KTCEMM
 * @0x607d/0x608a). INIT-only. */
static unsigned char cfg_read(unsigned char reg)
{
    io_write_byte(0x22u, reg);
    return io_read_byte(0x23u);
}
static void cfg_write(unsigned char reg, unsigned char val)
{
    io_write_byte(0x22u, reg);
    io_write_byte(0x23u, val);
}

/* Detect + program + enable a C&T 82C631 chipset EMS mapper (RE'd from KTCEMM.SYS --
 * docs/re/ct-neat-82c631.md). The 82C631's EMS config lives in reg 0x6D: probe its
 * writability with the driver's own register test (@0x6032: round-trip 0x05 then 0x0A
 * through the low nibble). If it holds, the chipset is present -- PROGRAM reg 0x6D so
 * its window lands at bd->io_base / bd->frame_seg (frame_seg = 0xC000|((6D&0xF0)<<6);
 * base = 0x208|((6D&0x0F)<<4)), then ENABLE via master-control reg 0xB0 = (base>>4)|0xC0
 * (@0x6172). After this the chipset presents a Kingston-compatible I/O window at
 * bd->io_base, which the runtime map (EMIT_KINGSTON_C631) drives. Returns 1 on success,
 * 0 if reg 0x6D is not writable (chipset absent) -- restoring reg 0x6D and enabling
 * nothing. INIT-only; the 0x22/0x23 seam makes it host-testable; idempotent. */
static unsigned char g_ct_saved_6d;
static unsigned char g_ct_saved_b0;

int bd_chipset_enable(const board_descriptor_t *bd)
{
    unsigned char saved, r5, ra, reg6d;
    unsigned int  base, frame;

    if (bd == 0 || !bd->chipset_enable) return 0;
    base  = bd->io_base;
    frame = bd->frame_seg;

    /* Detect: reg 0x6D low-nibble writability round-trip. Do NOT touch reg 0xB0
     * until 0x6D confirms the chipset is present (0xB0 has bit 4 set). */
    saved = cfg_read(0x6Du);
    g_ct_saved_6d = saved;
    cfg_write(0x6Du, (unsigned char)((saved & 0xF0u) | 0x05u));
    r5 = (unsigned char)(cfg_read(0x6Du) & 0x0Fu);
    cfg_write(0x6Du, (unsigned char)((saved & 0xF0u) | 0x0Au));
    ra = (unsigned char)(cfg_read(0x6Du) & 0x0Fu);
    if (r5 != 0x05u || ra != 0x0Au) {                  /* not writable -> chipset absent */
        cfg_write(0x6Du, saved);                       /* restore; program nothing */
        return 0;
    }

    /* Program the frame + I/O base into reg 0x6D, then enable via reg 0xB0. */
    g_ct_saved_b0 = cfg_read(0xB0u);
    reg6d = (unsigned char)(((((frame - 0xC000u) >> 6) & 0xF0u)) |
                            (((base - 0x208u) >> 4) & 0x0Fu));
    cfg_write(0x6Du, reg6d);
    cfg_write(0xB0u, (unsigned char)(((base >> 4) & 0x3Fu) | 0xC0u));
    return 1;
}

static int bd_probe_headland(const board_descriptor_t *bd)
{
    unsigned int  base  = bd->io_base;                 /* data port (0x1EC)      */
    unsigned int  mar   = base + 2u;                   /* MAR select   (0x1EE)   */
    unsigned int  frame = bd->frame_seg;
    unsigned long lin   = (unsigned long)frame << 4;   /* frame linear address   */
    unsigned int  slot  = (lin >= 0xC0000UL)           /* window-0 page-register */
                              ? (unsigned int)(((lin - 0x20000UL) >> 14) - 16u)
                              : (unsigned int)((lin >> 14) - 16u);
    unsigned char orig_cr0, save0, save1;
    int backed;

    if (bd_frame_excluded(frame)) return 0;            /* honor /EXCLUDE= */

    /* Save cr0, disable Headland EMS first, and verify frame:0 is NOT already
     * writable RAM (e.g. static UMB or NIC SRAM) -- prevents universal false
     * positives on non-Headland machines with writable RAM at D000:0000! */
    io_write_byte(base + 1u, 0x00u);
    orig_cr0 = io_read_byte(base + 3u);
    io_write_byte(base + 1u, 0x00u);
    io_write_byte(base + 3u, (unsigned char)(orig_cr0 & ~0x02u));

    save0 = bd_mem_read(frame, 0u);
    bd_mem_write(frame, 0u, (unsigned char)(save0 ^ 0x55u));
    {
        unsigned char rd0 = bd_mem_read(frame, 0u);
        bd_mem_write(frame, 0u, save0);                /* ALWAYS restore baseline byte (MR1) */
        if (rd0 == (unsigned char)(save0 ^ 0x55u)) {
            io_write_byte(base + 1u, 0x00u);
            io_write_byte(base + 3u, orig_cr0);
            return 0;
        }
    }

    /* Enable global Headland EMS (bit 1), map page 1 into window 0 via 16-bit
     * word write (0x0301 = bit9 enable + bank2 + page1), verify RAM appears. */
    io_write_byte(base + 1u, 0x00u);
    io_write_byte(base + 3u, (unsigned char)((orig_cr0 == 0xFFu ? 0x00u : orig_cr0) | 0x02u));
    io_write_byte(mar, (unsigned char)slot);
    bd_outw(base, 0x0301u);

    save1 = bd_mem_read(frame, 0u);
    bd_mem_write(frame, 0u, 0x5Au);
    backed = (bd_mem_read(frame, 0u) == 0x5Au);
    if (backed) {
        bd_mem_write(frame, 0u, 0xA5u);
        backed = (bd_mem_read(frame, 0u) == 0xA5u);
    }
    bd_mem_write(frame, 0u, save1);                    /* ALWAYS restore page byte (MR1) */

    /* Always unmap window 0 with a full 16-bit word write (0x0000 clears bit 9
     * enable; a byte write leaves the upper byte 0xFF with bit 9 still SET!). */
    io_write_byte(mar, (unsigned char)slot);
    bd_outw(base, 0x0000u);

    if (!backed) {
        io_write_byte(base + 1u, 0x00u);
        io_write_byte(base + 3u, orig_cr0);
    }
    return backed;
}

/* Frame-backing verification. A register round-trip identifies a board's decode
 * style + base, but two same-base high-offset boards (EV-165A @ E000 vs Above Board
 * Plus 8 @ C000) are register-INDISTINGUISHABLE -- only the fixed frame tells them
 * apart. So once the registers match, confirm RAM actually appears at THIS
 * descriptor's frame_seg: map page 0 to window 0 and round-trip a signature through
 * frame:0 (the same anchor bd_count_pages uses). A descriptor whose frame is
 * elsewhere reads open bus and is rejected, making the detect-table order robust --
 * each board matches only when its frame is backed. INIT-safe: writes board RAM at
 * frame:0 (nothing owns the frame yet) and leaves window 0 unmapped. Boards with no
 * UMA frame / not round-trip-probed (frame_seg < A000) are not gated (return 1). */
static int bd_frame_backed(const board_descriptor_t *bd)
{
    unsigned int  port  = window0_port(bd);
    unsigned int  frame = bd->frame_seg;
    unsigned char save;
    int           backed;

    if (port == 0 || frame < 0xA000u) return 1;    /* not frame-probeable: don't gate */
    if (bd_frame_excluded(frame))     return 0;    /* honor /EXCLUDE= */

    bd_map_window0(bd, 0u);
    save = bd_mem_read(frame, 0u);
    bd_mem_write(frame, 0u, 0x5Au);
    backed = (bd_mem_read(frame, 0u) == 0x5Au);
    if (backed) {                                  /* second value rejects a stuck line */
        bd_mem_write(frame, 0u, 0xA5u);
        backed = (bd_mem_read(frame, 0u) == 0xA5u);
    }
    bd_mem_write(frame, 0u, save);                 /* restore original byte */
    io_write_byte(port, bd->unmap_value);          /* leave window 0 unmapped */
    return backed;
}

int bd_probe(const board_descriptor_t *bd)
{
    unsigned int  port;
    unsigned char w1, w2, r1, r2;
    /* Two distinct, in-range physical pages to round-trip. */
    const unsigned char p1 = 0x01, p2 = 0x02;

    if (bd == 0) return 0;
    /* Honor /EXCLUDE= BEFORE any register write, chipset enable, or frame
     * mapping (covers Kingston, NEAT, Headland, and conventional boards - HR5). */
    if (bd_frame_excluded(bd->frame_seg)) return 0;
    if (bd->chipset_enable) {
        int ok;
        if (!bd_chipset_enable(bd)) return 0;
        ok = bd_probe_kingston(bd);
        if (!ok) {
            /* Restore chipset 0x6D & 0xB0 on miss so non-82C631 chipsets stay clean. */
            cfg_write(0xB0u, g_ct_saved_b0);
            cfg_write(0x6Du, g_ct_saved_6d);
        }
        return ok;
    }
    if (bd->emitter == EMIT_KINGSTON_C631) return bd_probe_kingston(bd);
    if (bd->emitter == EMIT_INDEX_DATA)    return bd_probe_headland(bd);
    if (!bd->readable) return 0;
    port = window0_port(bd);
    if (port == 0) return 0;
    if (p1 > bd->max_page || p2 > bd->max_page) return 0;

    /* Round-trip BEFORE bd_program_frame() so non-present boards never get
     * odd-port frame-latch writes (0x259/0x4259/0x8259). */
    w1 = (unsigned char)(p1 | bd->attr_byte);
    w2 = (unsigned char)(p2 | bd->attr_byte);

    io_write_byte(port, w1);
    r1 = io_read_byte(port);
    io_write_byte(port, w2);
    r2 = io_read_byte(port);

    if (bd->emitter == EMIT_CONSECUTIVE && bd->attr_byte == 0u) {
        /* Consecutive readable boards (PicoMEM) read back raw p or p|0x80. */
        if (!((r1 == p1 && r2 == p2) ||
              (r1 == (unsigned char)(p1 | 0x80u) && r2 == (unsigned char)(p2 | 0x80u)))) {
            io_write_byte(port, bd->unmap_value);
            return 0;
        }
    } else if (r1 != (unsigned char)(p1 | 0x80u) ||
               r2 != (unsigned char)(p2 | 0x80u)) {
        io_write_byte(port, bd->unmap_value);
        return 0;
    }
    bd_program_frame(bd);              /* registers matched -> safe to latch frame */
    return bd_frame_backed(bd);
}

/* Latch `page` into window 0's page register (same encoding bd_probe writes:
 * page | attr_byte -- attr 0x80 sets the high-offset enable bit, 0 on
 * consecutive where the raw page value is the register). */
static void bd_map_window0(const board_descriptor_t *bd, unsigned int page)
{
    io_write_byte(window0_port(bd), (unsigned char)(page | bd->attr_byte));
}

unsigned int bd_count_pages(const board_descriptor_t *bd)
{
    unsigned int  port, frame, p, installed;
    unsigned char s0, sp, rb, a0;

    if (bd == 0) return 0;
    port  = window0_port(bd);
    frame = bd->frame_seg;
    if (port == 0 || frame < 0xA000u) return 0;    /* non-probeable / no UMA frame */
    if (bd_frame_excluded(frame))     return 0;    /* honor /EXCLUDE= */
    bd_program_frame(bd);                          /* prog_frame boards: place the frame */

    /* Anchor: page 0 must hold RAM, or we cannot size the board this way. */
    bd_map_window0(bd, 0u);
    s0 = 0xA5;
    bd_mem_write(frame, 0u, s0);
    if (bd_mem_read(frame, 0u) != s0) {
        io_write_byte(port, bd->unmap_value);
        return 0;
    }
    installed = 1u;

    /* Walk up: a populated page round-trips its own signature AND leaves page 0
     * intact. Open bus (rb != sp) ends a float board; a disturbed anchor
     * (a0 != s0) ends a wrap-aliasing board. Signatures are 0x40..0x7F: never
     * 0xFF (open bus) and never s0 (so an alias onto page 0 is detectable). */
    for (p = 1u; p <= bd->max_page; p++) {
        sp = (unsigned char)(0x40u | (p & 0x3Fu));
        bd_map_window0(bd, p);
        bd_mem_write(frame, 0u, sp);
        rb = bd_mem_read(frame, 0u);
        bd_map_window0(bd, 0u);                    /* anti-alias: re-check page 0 */
        a0 = bd_mem_read(frame, 0u);
        if (rb != sp || a0 != s0) {
#if defined(CACHE_TRACE)
            /* Break-page diagnostics, two channels:
             * (1) E6 <p> EA <rb> EB <a0> postcards (dual-port; markers 0xE0+
             *     vs data <0x80 so on-change POST capture can't collapse).
             * (2) A stash in BOARD RAM at max_page offsets 0..4
             *     (D1 A6 <p> <rb> <a0>): survives the run and is readable by a
             *     later client (boardmap `dump`) even where no postcard channel
             *     exists -- max_page sits outside any undercounted pool, so the
             *     XMS client can't clobber it. Diagnoses walks that stop early
             *     only in the driver-seed context (the "122 pages" puzzle). */
            io_write_byte(0x80, 0xE6); io_write_byte(0xE9, 0xE6);
            io_write_byte(0x80, (unsigned char) p);  io_write_byte(0xE9, (unsigned char) p);
            io_write_byte(0x80, 0xEA); io_write_byte(0xE9, 0xEA);
            io_write_byte(0x80, rb);   io_write_byte(0xE9, rb);
            io_write_byte(0x80, 0xEB); io_write_byte(0xE9, 0xEB);
            io_write_byte(0x80, a0);   io_write_byte(0xE9, a0);
            bd_map_window0(bd, bd->max_page);
            bd_mem_write(frame, 0u, 0xD1);
            bd_mem_write(frame, 1u, 0xA6);
            bd_mem_write(frame, 2u, (unsigned char) p);
            bd_mem_write(frame, 3u, rb);
            bd_mem_write(frame, 4u, a0);
#endif
            break;
        }
        installed = p + 1u;
    }

    io_write_byte(port, bd->unmap_value);          /* leave window 0 unmapped */
    return installed;
}

const board_descriptor_t *bd_detect(int tier)
{
    /* Tier-0 candidate order: most-specific / likeliest first. A BUS16_ONLY
     * card (AST RAMpage 286) is in the list but the slot gate skips it on an
     * 8-bit slot. Each board is probed at its default base; scanning a board's
     * full base-option list is a later refinement. */
    /* board_kingston_ktm16at (CHIPS 82C631) last: fully RE'd now (map/unmap/probe),
     * BUS16_ONLY so the slot gate skips it on a tier-0 8-bit slot (recognized on
     * 286+). Its dedicated bd_probe_kingston enables base+5 and round-trips through
     * base+3, so it never matches the single-register families probed before it. */
    /* board_everex_ev165a shares base 0x258 + the high-offset model with the Above
     * Board Plus 8, differing only in its fixed E000 frame. bd_frame_backed makes the
     * two self-select: on an EV-165A machine the Above Board probe's C000 frame reads
     * open bus and is rejected, so the walk falls through to EV-165A (E000). */
    static const board_descriptor_t *const table[] = {
        &board_ems5150t,
        &board_lotech_2mb,
        &board_picomem_ems,
        &board_above_board_plus8,
        &board_above_board_plus,
        &board_everex_ev165a,
        &board_everex_ev159,   /* after ev165a: programs its D000 frame, so ev165a's
                                * E000 frame-check falls through to here on an EV-159 */
        &board_ast_rampagext,  /* 86Box `rampage`: plain high-offset 0x218/E000 (unique
                                * base). Round-trip probed, unlike the absolute-window
                                * board_ast_rampage286 below -- the validatable AST card. */
        &board_boca_ramxt,     /* 86Box `brxt`: high-offset 0x268/D000. Shares base 0x268
                                * with the consecutive PicoMEM but self-selects by
                                * decode-attr + frame-backing (D000 vs PicoMEM E000). */
        &board_boca_ramat,     /* 86Box `brat`: the 16-bit AT sibling, same high-offset
                                * model + ports as BocaRAM/XT above (isamem routes both
                                * BRAT and AboveBoard through one case). Electrically
                                * indistinguishable from the XT by probe, so it sits AFTER
                                * it -- the 8-bit XT wins auto-detect (as Plus8 precedes
                                * Plus); BRAT is reached explicitly (boardmap bocaat). */
        &board_ast_rampage286,
        &board_kingston_ktm16at,
        /* C&T 82C631 chipset EMS last: its probe first runs the 0x22/0x23
         * detect+program+enable (bd_chipset_enable); on a non-chipset machine reg 0x6D
         * is not writable so it returns 0 and this never false-matches the add-in board
         * probed above. On a chipset machine it programs base 0x258 and presents the
         * Kingston window verified by bd_probe_kingston. */
        &board_ct_neat,
        /* Headland HT12/HT18 chipset EMS last: EMIT_INDEX_DATA, its bd_probe_headland
         * drives the 0x1EC-0x1EF CRI/MAR ports (disjoint from every family above), runs
         * the CRI enable, and gates on a frame round-trip -- so on a non-Headland machine
         * the frame reads open bus and it never false-matches. */
        &board_headland_ht18,
        0
    };
    int i;
    for (i = 0; table[i] != 0; i++) {
        if (!bd_slot_eligible(table[i], tier)) continue;
        if (bd_probe(table[i])) return table[i];
    }
    return 0;
}

#if defined(__WATCOMC__)
#pragma code_seg ( )                      /* back to default _TEXT */
#endif
