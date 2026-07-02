/*============================================================================
 * board.c - Board descriptors + descriptor-driven map emitter
 *============================================================================*/

#include "board.h"

/*--- Filled descriptors ----------------------------------------------------*/

/* AST RAMpage 286: base 0x218, per-map commit at base|0x4001 (0x4219),
 * windows addressed by absolute UMA position (window = seg>>10), 9-bit page.
 * attr_byte 0x00 so the emitter reproduces the verified golden vector. */
const board_descriptor_t board_ast_rampage286 = {
    "AST RAMpage 286", EMIT_AST_RAMPAGE,
    0x0218,            /* io_base                                  */
    0x0000,            /* frame_seg (unused: AST maps across UMA)  */
    64,                /* window_count                             */
    511,               /* max_page (9-bit)                         */
    0,                 /* page_bias (encoding lives in emitter)    */
    0x00,              /* attr_byte                                */
    0,                 /* unmap_value (AST uses the control bank)  */
    COMMIT_PER_MAP, 0x4219, /* commit_port = 0x0218 | 0x4001        */
    0,                 /* readable: status bit only                */
    16,                /* bus_width: 286 AT card (16-bit)          */
    BUS16_ONLY         /* slot_compat: true 16-bit AT card         */
};

/* Lo-tech 2MB EMS: base 0x260, 4 windows in a 64KB frame at E000h, raw page
 * number 0..127, no commit, write-only; unmap = 0xFF. CONFIRMED against the
 * published LTEMM r01 source (lotech-analysis/): consecutive ports ("registers
 * sequential from base", INC BX), PHYS_PAGES=4, PAGE_MAX=128, DIS_EMS=0FFH. */
const board_descriptor_t board_lotech_2mb = {
    "Lo-tech 2MB EMS", EMIT_CONSECUTIVE,
    0x0260, 0xE000, 4, 127, 0, 0x00, 0xFF,
    COMMIT_NONE, 0, 0, 8,  /* bus_width: 8-bit XT card */
    BUS8                   /* slot_compat: native 8-bit */
};

/* PicoMEM (EMS mode): Lo-tech-compatible but base 0x268, frame D000/E000,
 * up to 256 pages, readable registers. */
const board_descriptor_t board_picomem_ems = {
    "PicoMEM (EMS)", EMIT_CONSECUTIVE,
    0x0268, 0xE000, 4, 255, 0, 0x00, 0xFF,
    COMMIT_NONE, 0, 1, 8,  /* readable; bus_width 8-bit ISA */
    BUS8                   /* slot_compat: native 8-bit */
};

/* Intel Above Board Plus (16-bit ISA, LIM EMS 4.0) - RE: aboveboard-analysis/.
 * Page-mapping register at port = base | (window<<14); value = page | enable
 * (attr_byte 0x80); no commit (write-through); registers read back. base 0x258
 * and frame seg are configurable (SETBOARD / EMM.SYS "AT <port> EP=<frame>").
 * window_count 4 = the 64KB EMS page frame; EMS-4.0 >4-window banking (the
 * 0x36F0 descriptor decode) is TODO. */
const board_descriptor_t board_above_board_plus = {
    "Intel Above Board Plus", EMIT_HIGH_OFFSET,
    0x0258,            /* io_base (configurable)                   */
    0xC000,            /* frame_seg (configurable; EP= arg)        */
    4,                 /* window_count (64KB frame)                */
    127,               /* max_page (7-bit page field)             */
    0,                 /* page_bias                                */
    0x80,              /* attr_byte = enable bit OR'd into page    */
    0x00,              /* unmap_value (OUT 0 clears the enable bit)*/
    COMMIT_NONE, 0,
    1,                 /* readable (page reg returns page|enable)  */
    16,                /* bus_width: 16-bit EMS window             */
    BUS16_FALLBACK     /* slot_compat: 16-bit card, 8-bit fallback */
};

/* Intel Above Board Plus 8 (8-bit ISA): identical register model -- the SAME
 * emitter, base, windows, encoding -- differing only in the EMS-window bus
 * width. This 8-bit twin of the 16-bit Plus is the standing test gate. */
const board_descriptor_t board_above_board_plus8 = {
    "Intel Above Board Plus 8", EMIT_HIGH_OFFSET,
    0x0258, 0xC000, 4, 127, 0, 0x80, 0x00,
    COMMIT_NONE, 0, 1,
    8,                 /* bus_width: 8-bit EMS window (only delta) */
    BUS8               /* slot_compat: native 8-bit */
};

/* Micro Mainframe EMS-5150(T): 8-bit PC/XT EMS card. 86Box `ems5150`
 * (src/device/isamem.c): generic high-offset page registers -- OUT base|(W<<14),
 * value page|0x80 (enable); FIXED frame at D000h; 4 windows; 7-bit page (2MB).
 * Base is a 2-port window {208,20A,20C,20E} (daughterboard-stackable). Register
 * model is identical to the Above Board, differing only in the fixed frame and
 * base. See docs/86BOX_EMS_CARDS.md. */
const board_descriptor_t board_ems5150t = {
    "Micro Mainframe EMS-5150T", EMIT_HIGH_OFFSET,
    0x0208,            /* io_base (default; {208,20A,20C,20E})     */
    0xD000,            /* frame_seg (FIXED in the card)            */
    4,                 /* window_count (64KB frame)                */
    127,               /* max_page (7-bit page field; 2MB)         */
    0,                 /* page_bias                                */
    0x80,              /* attr_byte = enable bit OR'd into page    */
    0x00,              /* unmap_value (bit7 clear disables)        */
    COMMIT_NONE, 0,
    1,                 /* readable (page reg returns page|enable)  */
    8,                 /* bus_width: 8-bit PC/XT card              */
    BUS8               /* slot_compat: native 8-bit                */
};

/* Kingston KTM-16AT ("ATaboard!"): 16-bit ISA/AT RAM board for 286/386SX, up to
 * 16 MB across two banks of 30-pin parity SIMMs, with a CHIPS & Technologies
 * P82C631 EMS/memory controller giving HARDWARE LIM EMS 4.0 (the 82C631 does the
 * EMS address translation / page-window mapping, so it does real EMS on a 286 with
 * no 386 paging). Multi-mode: conventional backfill <640K, linear EXTENDED up to
 * 16 MB, and paged EMS 4.0 up to 16 MB. Driver KTCEMM.SYS (Kingston Option Disk;
 * KTCSETUP configures), default I/O 0208h, FRAME/IOADDR/HANDLES/EXCLUDE/INCLUDE/
 * SCAVENGE options; reports "Alternate Register Set(s) Found" => >1 page-map
 * context (EMS 4.0 save/restore). See docs/EMS_BOARD_CATALOG.md §4.1 for the full
 * switch/IOADDR/FRAME tables and the RE plan.
 *
 * REGISTER MODEL RE'd from KTCEMM.SYS -- the 4 gates are now CLOSED. The add-in path
 * is NOT high-offset: it is a Kingston/C&T contiguous base-port mapper, captured as
 * EMIT_KINGSTON_C631. Confirmed from the disassembly:
 *   base+0  status / current register-set (low 3 bits)        [@0x1590]
 *   base+1  alternate register-set select                     [@0x6acc]
 *   base+2  logical-map-register select (0..3Fh)              [map @0x1744]
 *   base+3  physical page low                                 [map @0x1744]
 *   base+4  physical page high / control (& 0x83)             [map @0x1773]
 *   base+5  control/enable; OR 0xC0 to enable the mapper       [@0x1602]
 * Gate resolutions: window W -> logical register W (0..3 for the 64KB frame; the
 * primitive takes a direct 0..63 register). UNMAP = physical page 0x3FF (@0x1759,
 * kept verbatim in board mode) -> synth_kingston_unmap. PROBE = enable base+5|0xC0
 * then round-trip 0x55/0xAA through base+3 under control at base+4 (KTCEMM register
 * test @0x62f6) -> bd_probe_kingston. max_page 1023 CONFIRMED by the 0x3FF page mask.
 * Now WIRED INTO bd_detect (BUS16_ONLY -> the slot gate keeps it off a tier-0 8-bit
 * slot; recognized on 286+). frame_seg default (E000) + the EMS-4.0 >4-window banking
 * remain the open follow-ups, not gates. */
const board_descriptor_t board_kingston_ktm16at = {
    "Kingston KTM-16AT (ATaboard!)", EMIT_KINGSTON_C631, /* RE'd: map+unmap+probe */
    0x0208,            /* io_base (default; {0208,0218,0258,0268,02A8,02B8,02E8}) */
    0xE000,            /* frame_seg (configurable C000..E000 + CC00/E400/E800/EC00; default) */
    4,                 /* window_count (64KB EMS frame; >4 EMS-4.0 banking is future) */
    1023,              /* max_page (10-bit page reg, 0x3FF mask = 16 MB) -- CONFIRMED */
    0,                 /* page_bias                                */
    0x00,              /* attr_byte (unused; selector carries no enable bit) */
    0xFF,              /* unmap_value: page-low of the 0x3FF disable sentinel */
    COMMIT_NONE, 0,    /* no per-map commit (the 3 OUTs take effect immediately) */
    1,                 /* readable (base+3/+4 read back the page; base+5 enable first) */
    16,                /* bus_width: 16-bit AT card                */
    BUS16_ONLY         /* slot_compat: needs a 16-bit AT slot      */
};

/*--- Consecutive-family emitter --------------------------------------------*
 * OUT (base+window), page+bias  [+ optional per-map commit], IF-preserving.  */
static size_t synth_consecutive(const board_descriptor_t *bd, unsigned char *buf,
                                unsigned char window, unsigned int page)
{
    size_t       p = 0;
    unsigned int port;

    if (window >= bd->window_count) return 0;
    if (page > bd->max_page) return 0;
    port = bd->io_base + window;

    buf[p++] = 0x9C;                                /* PUSHF              */
    buf[p++] = 0xFA;                                /* CLI                */
    buf[p++] = 0xBA;                                /* MOV DX, port       */
    buf[p++] = (unsigned char)(port & 0xFF);
    buf[p++] = (unsigned char)((port >> 8) & 0xFF);
    buf[p++] = 0xB0;                                /* MOV AL, page+bias  */
    buf[p++] = (unsigned char)(page + bd->page_bias);
    buf[p++] = 0xEE;                                /* OUT DX, AL         */

    if (bd->commit == COMMIT_PER_MAP) {
        buf[p++] = 0xBA;                            /* MOV DX, commit_port*/
        buf[p++] = (unsigned char)(bd->commit_port & 0xFF);
        buf[p++] = (unsigned char)((bd->commit_port >> 8) & 0xFF);
        buf[p++] = 0xB0; buf[p++] = 0x01;           /* MOV AL, 1          */
        buf[p++] = 0xEE;                            /* OUT DX, AL         */
    }

    buf[p++] = 0x9D;                                /* POPF               */
    buf[p++] = 0xC3;                                /* RET                */
    return p;
}

/*--- High-offset family emitter (Intel Above Board Plus / Plus 8) -----------*
 * port = base | (window << 14); OUT DX, (page | enable-bit). The value
 * encoding (page#|0x80) and the strided register port were both confirmed by
 * RE of EMM.SYS and against 86Box isamem.c. IF-preserving. Bus width does NOT
 * affect this path -- the mapping registers are 8-bit I/O on Plus and Plus 8
 * alike, so a single emitter serves both descriptors.                        */
static size_t synth_high_offset(const board_descriptor_t *bd, unsigned char *buf,
                                unsigned char window, unsigned int page)
{
    size_t       p = 0;
    unsigned int port;

    if (window >= bd->window_count) return 0;
    if (page > bd->max_page) return 0;
    port = bd->io_base | ((unsigned int)window << 14);   /* W selects high bits */

    buf[p++] = 0x9C;                                /* PUSHF                  */
    buf[p++] = 0xFA;                                /* CLI                    */
    buf[p++] = 0xBA;                                /* MOV DX, port           */
    buf[p++] = (unsigned char)(port & 0xFF);
    buf[p++] = (unsigned char)((port >> 8) & 0xFF);
    buf[p++] = 0xB0;                                /* MOV AL, page | enable  */
    buf[p++] = (unsigned char)((page | bd->attr_byte) & 0xFF);
    buf[p++] = 0xEE;                                /* OUT DX, AL             */
    buf[p++] = 0x9D;                                /* POPF                   */
    buf[p++] = 0xC3;                                /* RET                    */
    return p;
}

/*--- Kingston/C&T 82C631 add-in family (KTM-16AT) --------------------------*
 * The map primitive disassembled from KTCEMM.SYS @1744h: a logical-map-register
 * SELECT then a two-byte physical page, on consecutive ports above io_base:
 *   OUT base+2, window & 3Fh        ; select the logical map register
 *   OUT base+3, page low            ; physical page bits 7..0
 *   OUT base+4, (page>>8) & 3       ; physical page bits 9..8 (10-bit -> 16 MB);
 *                                   ;   the other base+4 bits are control (TBD=0)
 * IF-preserving. NB: this reproduces the driver's primitive SEMANTICS, not its
 * exact opcode bytes (we have the disassembly, not a captured golden vector). The
 * window->logical-register identity (0..3) and the base+4 control bits are still
 * gated RE questions (EMS_BOARD_CATALOG.md §4.1), so this board is kept out of
 * bd_detect and nothing calls this at run time -- it is exercised only by tests. */
static size_t synth_kingston(const board_descriptor_t *bd, unsigned char *buf,
                             unsigned char window, unsigned int page)
{
    size_t       p = 0;
    unsigned int base = bd->io_base;

    if (window >= bd->window_count) return 0;
    if (page > bd->max_page) return 0;

    buf[p++] = 0x9C;                                /* PUSHF                        */
    buf[p++] = 0xFA;                                /* CLI                          */
    buf[p++] = 0xBA;                                /* MOV DX, base+2 (map-reg sel) */
    buf[p++] = (unsigned char)((base + 2) & 0xFF);
    buf[p++] = (unsigned char)(((base + 2) >> 8) & 0xFF);
    buf[p++] = 0xB0;                                /* MOV AL, window & 3Fh         */
    buf[p++] = (unsigned char)(window & 0x3Fu);
    buf[p++] = 0xEE;                                /* OUT DX, AL                   */
    buf[p++] = 0x42;                                /* INC DX  (-> base+3)          */
    buf[p++] = 0xB0;                                /* MOV AL, page low             */
    buf[p++] = (unsigned char)(page & 0xFF);
    buf[p++] = 0xEE;                                /* OUT DX, AL                   */
    buf[p++] = 0x42;                                /* INC DX  (-> base+4)          */
    buf[p++] = 0xB0;                                /* MOV AL, page high/ctrl       */
    buf[p++] = (unsigned char)((page >> 8) & 0x83u); /* KTCEMM @1773: AH & 0x83     */
    buf[p++] = 0xEE;                                /* OUT DX, AL                   */
    buf[p++] = 0x9D;                                /* POPF                         */
    buf[p++] = 0xC3;                                /* RET                          */
    return p;
}

/* Kingston/82C631 UNMAP: select the window's logical register, then write physical
 * page 0x3FF -- the disabled-window sentinel KTCEMM.SYS uses for the add-in board
 * (confirmed at KTCEMM @0x1759: a map of page 0x3FF is kept verbatim in board mode).
 * Same base+2/+3/+4 ports as the map; page 0x3FF = lo 0xFF, hi (0x3FF>>8)&0x83=0x03. */
static size_t synth_kingston_unmap(const board_descriptor_t *bd, unsigned char *buf,
                                   unsigned char window)
{
    size_t       p = 0;
    unsigned int base = bd->io_base;

    if (window >= bd->window_count) return 0;

    buf[p++] = 0x9C;                                /* PUSHF                        */
    buf[p++] = 0xFA;                                /* CLI                          */
    buf[p++] = 0xBA;                                /* MOV DX, base+2 (map-reg sel) */
    buf[p++] = (unsigned char)((base + 2) & 0xFF);
    buf[p++] = (unsigned char)(((base + 2) >> 8) & 0xFF);
    buf[p++] = 0xB0;                                /* MOV AL, window & 3Fh         */
    buf[p++] = (unsigned char)(window & 0x3Fu);
    buf[p++] = 0xEE;                                /* OUT DX, AL                   */
    buf[p++] = 0x42;                                /* INC DX  (-> base+3)          */
    buf[p++] = 0xB0; buf[p++] = 0xFF;               /* MOV AL, 0FFh (page 0x3FF lo) */
    buf[p++] = 0xEE;                                /* OUT DX, AL                   */
    buf[p++] = 0x42;                                /* INC DX  (-> base+4)          */
    buf[p++] = 0xB0; buf[p++] = 0x03;               /* MOV AL, 03h  (page 0x3FF hi) */
    buf[p++] = 0xEE;                                /* OUT DX, AL                   */
    buf[p++] = 0x9D;                                /* POPF                         */
    buf[p++] = 0xC3;                                /* RET                          */
    return p;
}

size_t bd_synthesize_map(const board_descriptor_t *bd, unsigned char *buf,
                         unsigned char window, unsigned int page)
{
    switch (bd->emitter) {
    case EMIT_AST_RAMPAGE: {
        RampageConfig cfg;
        cfg.base_port      = bd->io_base;
        cfg.attribute_byte = bd->attr_byte;
        /* reuse the byte-verified AST emitter from jit.c */
        return synthesize_map_page(buf, &cfg, window, (uint16_t)page);
    }
    case EMIT_CONSECUTIVE:
        return synth_consecutive(bd, buf, window, page);
    case EMIT_HIGH_OFFSET:
        return synth_high_offset(bd, buf, window, page);
    case EMIT_KINGSTON_C631:
        return synth_kingston(bd, buf, window, page);
    default:
        return 0;   /* EMIT_INDEX_DATA not yet implemented */
    }
}

/* Direct-OUT fast path: the single-OUT families program a window with one
 * `OUT DX, AL` -- consecutive boards with no per-map commit (Lo-tech, PicoMEM)
 * and the high-offset family (Above Board, EMS-5150T). Computing the (port,
 * value) here lets ems_board_map() drive the bank register directly on the
 * target, skipping the JIT emit + indirect call on the hot 44h/50h map path.
 * Returns 1 and fills port/val when eligible, else 0 (AST commit sequences,
 * consecutive+commit, index/data -- those keep the full emitter). The bounds and
 * encoding match synth_consecutive/synth_high_offset above byte-for-byte;
 * test_ems_board.c asserts the two never diverge. */
int bd_map_io(const board_descriptor_t *bd, unsigned char window, unsigned int page,
              unsigned int *port, unsigned int *val)
{
    if (bd == 0)                     return 0;
    if (window >= bd->window_count)  return 0;
    if (page > bd->max_page)         return 0;

    switch (bd->emitter) {
    case EMIT_CONSECUTIVE:
        if (bd->commit != COMMIT_NONE) return 0;     /* commit step needs the emitter */
        *port = bd->io_base + window;
        *val  = (page + bd->page_bias) & 0xFFu;
        return 1;
    case EMIT_HIGH_OFFSET:
        *port = bd->io_base | ((unsigned int)window << 14);
        *val  = (page | bd->attr_byte) & 0xFFu;
        return 1;
    default:
        return 0;                                    /* AST / index-data / Kingston: full emitter */
    }
}

/*--- Unmap emitter ---------------------------------------------------------*
 * Physically disable a window by writing the descriptor's unmap_value to its
 * bank port -- the manager must call this when a window goes to EMS_NIL, else
 * the borrowed page stays mapped while the manager records "unmapped". Same
 * port computation as the map emitters; the value is unmap_value (0xFF on the
 * clones, 0x00 = enable-bit-clear on the high-offset family) instead of
 * (page|attr). A consecutive board that commits per map re-issues the commit so
 * the disable takes effect. IF-preserving, near RET. Returns bytes written, or
 * 0 for window-out-of-range / an unsupported family. AST/index-data unmap is
 * not emitted here -- AST is BUS16_ONLY (never a tier-0 backend) and disables
 * through its control bank, not a unmap_value write.                          */
size_t bd_synthesize_unmap(const board_descriptor_t *bd, unsigned char *buf,
                           unsigned char window)
{
    size_t       p = 0;
    unsigned int port;

    if (window >= bd->window_count) return 0;

    if (bd->emitter == EMIT_KINGSTON_C631)           /* 3-write base+2/+3/+4 unmap */
        return synth_kingston_unmap(bd, buf, window);

    switch (bd->emitter) {
    case EMIT_CONSECUTIVE: port = bd->io_base + window;                       break;
    case EMIT_HIGH_OFFSET: port = bd->io_base | ((unsigned int)window << 14); break;
    default:               return 0;   /* AST / index-data: not emitted here  */
    }

    buf[p++] = 0x9C;                                /* PUSHF               */
    buf[p++] = 0xFA;                                /* CLI                 */
    buf[p++] = 0xBA;                                /* MOV DX, port        */
    buf[p++] = (unsigned char)(port & 0xFF);
    buf[p++] = (unsigned char)((port >> 8) & 0xFF);
    buf[p++] = 0xB0;                                /* MOV AL, unmap_value */
    buf[p++] = bd->unmap_value;
    buf[p++] = 0xEE;                                /* OUT DX, AL          */

    if (bd->emitter == EMIT_CONSECUTIVE && bd->commit == COMMIT_PER_MAP) {
        buf[p++] = 0xBA;                            /* MOV DX, commit_port */
        buf[p++] = (unsigned char)(bd->commit_port & 0xFF);
        buf[p++] = (unsigned char)((bd->commit_port >> 8) & 0xFF);
        buf[p++] = 0xB0; buf[p++] = 0x01;           /* MOV AL, 1           */
        buf[p++] = 0xEE;                            /* OUT DX, AL          */
    }

    buf[p++] = 0x9D;                                /* POPF                */
    buf[p++] = 0xC3;                                /* RET                 */
    return p;
}

/* Direct-OUT fast path for unmap: the single-OUT families disable a window with
 * one OUT of unmap_value. Mirrors bd_map_io's eligibility (consecutive w/o
 * commit, high-offset); fills port/val and returns 1, else 0 (commit/AST/index
 * keep the full emitter). Encoding matches bd_synthesize_unmap byte-for-byte
 * (test_ems_board.c asserts the two never diverge). */
int bd_unmap_io(const board_descriptor_t *bd, unsigned char window,
                unsigned int *port, unsigned int *val)
{
    if (bd == 0)                     return 0;
    if (window >= bd->window_count)  return 0;

    switch (bd->emitter) {
    case EMIT_CONSECUTIVE:
        if (bd->commit != COMMIT_NONE) return 0;     /* commit step needs the emitter */
        *port = bd->io_base + window;
        *val  = bd->unmap_value;
        return 1;
    case EMIT_HIGH_OFFSET:
        *port = bd->io_base | ((unsigned int)window << 14);
        *val  = bd->unmap_value;
        return 1;
    default:
        return 0;                                    /* AST / index-data / Kingston: full emitter */
    }
}

int bd_window_for_seg(const board_descriptor_t *bd, unsigned int seg)
{
    switch (bd->emitter) {
    case EMIT_AST_RAMPAGE:
        /* window = seg_hi >> 2 = seg >> 10  (0xD000 -> 52) */
        return (int)(seg >> 10);
    case EMIT_CONSECUTIVE:
    case EMIT_HIGH_OFFSET:
    case EMIT_KINGSTON_C631: {                        /* all map a UMA frame    */
        unsigned int w;
        if (seg < bd->frame_seg) return -1;
        w = (seg - bd->frame_seg) / 0x400u;          /* 16 KB = 0x400 paragraphs */
        return (w < (unsigned int)bd->window_count) ? (int)w : -1;
    }
    default:
        return -1;
    }
}
