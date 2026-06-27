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

int bd_probe(const board_descriptor_t *bd)
{
    unsigned int  port;
    unsigned char w1, w2, r1, r2;
    /* Two distinct, in-range physical pages to round-trip. */
    const unsigned char p1 = 0x01, p2 = 0x02;

    if (bd == 0 || !bd->readable) return 0;
    port = window0_port(bd);
    if (port == 0) return 0;
    if (p1 > bd->max_page || p2 > bd->max_page) return 0;

    /* The written value carries the enable attribute (0x80 on high-offset,
     * 0x00 on consecutive); both models read the register back as page|0x80
     * once a valid page is selected. Writing two distinct values and matching
     * both read-backs rejects a floating bus (always 0xFF) and stuck lines. */
    w1 = (unsigned char)(p1 | bd->attr_byte);
    w2 = (unsigned char)(p2 | bd->attr_byte);

    io_write_byte(port, w1);
    r1 = io_read_byte(port);
    io_write_byte(port, w2);
    r2 = io_read_byte(port);

    io_write_byte(port, bd->unmap_value);  /* leave window 0 unmapped */

    return (r1 == (unsigned char)(p1 | 0x80)) &&
           (r2 == (unsigned char)(p2 | 0x80));
}

const board_descriptor_t *bd_detect(int tier)
{
    /* Tier-0 candidate order: most-specific / likeliest first. A BUS16_ONLY
     * card (AST RAMpage 286) is in the list but the slot gate skips it on an
     * 8-bit slot. Each board is probed at its default base; scanning a board's
     * full base-option list is a later refinement. */
    static const board_descriptor_t *const table[] = {
        &board_ems5150t,
        &board_lotech_2mb,
        &board_picomem_ems,
        &board_above_board_plus8,
        &board_above_board_plus,
        &board_ast_rampage286,
        0
    };
    int i;
    for (i = 0; table[i] != 0; i++) {
        if (!bd_slot_eligible(table[i], tier)) continue;
        if (bd_probe(table[i])) return table[i];
    }
    return 0;
}
