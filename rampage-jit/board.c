/*============================================================================
 * board.c - Board descriptors + descriptor-driven map emitter
 *============================================================================*/

#include "board.h"

/*--- JIT fragments (pktdrv-style sentinel pipeline; docs/JIT_FRAGMENTS.md) --*
 * The map/unmap primitives are no longer hand-encoded EMIT_BYTE C: they are
 * NASM templates (the frag/ directory) assembled + sentinel-scanned at build by
 * tools/mkfrag.py into build/board_frags.h (byte templates + slot tables +
 * role tables). frag_synthesize() memcpys a template and computes each slot's
 * value from (descriptor, window, page). Unlike the pktdrv model this adapts,
 * whose single slot (io_base) is patched once at compose time, our slot
 * values change on EVERY call -- the fragment is a template, not an image.
 * The VID_* enum is what the generated role tables reference; it MUST be
 * defined before the include and kept in sync with mkfrag.py's ROLES. */
enum {
    VID_PAD = 0,
    VID_PORT_CONSEC,  VID_PORT_HIGHOFF, VID_PORT_COMMIT,
    VID_VAL_PAGEBIAS, VID_VAL_PAGEATTR, VID_VAL_UNMAP,
    VID_PORT_KSEL, VID_KWIN, VID_KPAGE_LO, VID_KPAGE_HI,
    VID_CONST_FF, VID_CONST_03,
    VID_PORT_ASTMAP, VID_AST_WINSEL, VID_AST_ATTR,
    VID_PORT_ASTBASE, VID_AST_PAGEREG, VID_PORT_ASTCOMMIT,
    VID_PORT_HL_MAR, VID_HL_MARVAL, VID_PORT_HL_DATA, VID_HL_PAGE, VID_HL_UNMAP
};
#include "build/board_frags.h"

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
    BUS16_ONLY,        /* slot_compat: true 16-bit AT card         */
    0, 0               /* prog_frame, chipset_enable               */
};

/* Lo-tech 2MB EMS: base 0x260, 4 windows in a 64KB frame at E000h, raw page
 * number 0..127, no commit, write-only; unmap = 0xFF. CONFIRMED against the
 * published LTEMM r01 source (lotech-analysis/): consecutive ports ("registers
 * sequential from base", INC BX), PHYS_PAGES=4, PAGE_MAX=128, DIS_EMS=0FFH. */
const board_descriptor_t board_lotech_2mb = {
    "Lo-tech 2MB EMS", EMIT_CONSECUTIVE,
    0x0260, 0xE000, 4, 127, 0, 0x00, 0xFF,
    COMMIT_NONE, 0, 0, 8,  /* bus_width: 8-bit XT card */
    BUS8,                  /* slot_compat: native 8-bit */
    0, 0                   /* prog_frame, chipset_enable */
};

/* PicoMEM (EMS mode): Lo-tech-compatible, base 0x268, frame D000/E000,
 * up to 255 pages (0..254; 0xFF is unmap_value), readable registers. */
const board_descriptor_t board_picomem_ems = {
    "PicoMEM (EMS)", EMIT_CONSECUTIVE,
    0x0268, 0xE000, 4, 254, 0, 0x00, 0xFF,
    COMMIT_NONE, 0, 1, 8,  /* readable; bus_width 8-bit ISA */
    BUS8,                  /* slot_compat: native 8-bit */
    0, 0                   /* prog_frame, chipset_enable */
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
    BUS16_FALLBACK,    /* slot_compat: 16-bit card, 8-bit fallback */
    0, 0               /* prog_frame, chipset_enable               */
};

/* Intel Above Board Plus 8 (8-bit ISA): identical register model -- the SAME
 * emitter, base, windows, encoding -- differing only in the EMS-window bus
 * width. This 8-bit twin of the 16-bit Plus is the standing test gate. */
const board_descriptor_t board_above_board_plus8 = {
    "Intel Above Board Plus 8", EMIT_HIGH_OFFSET,
    0x0258, 0xC000, 4, 127, 0, 0x80, 0x00,
    COMMIT_NONE, 0, 1,
    8,                 /* bus_width: 8-bit EMS window (only delta) */
    BUS8,              /* slot_compat: native 8-bit */
    0, 0               /* prog_frame, chipset_enable */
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
    BUS8,              /* slot_compat: native 8-bit                */
    0, 0               /* prog_frame, chipset_enable               */
};

/* Everex Maxi Magic EV-165A: 8-bit PC/XT EMS card. 86Box `ev165a` (isamem.c
 * ISAMEM_EV165A_CARD, always-compiled): the generic high-offset page-register
 * model -- OUT base|(W<<14), value page|0x80 -- IDENTICAL to the EMS-5150T and
 * Above Board, differing only in the FIXED frame at E000h (isamem sets
 * frame_addr[0]=0xe0000 unconditionally) and the base default 0x258. 8-bit (the
 * config has no `width` knob, so 86Box never sets FLAG_WIDE). EMS mode is
 * config-gated (`ems=1`); base options {208,218,258,268,2A8,2B8,2E8}. This is the
 * lowest-risk validatable drop-in -- an ems5150 twin at frame E000. See
 * docs/re/everex-ev165a.md. */
const board_descriptor_t board_everex_ev165a = {
    "Everex Maxi Magic EV-165A", EMIT_HIGH_OFFSET,
    0x0258,            /* io_base (default; {208,218,258,268,2A8,2B8,2E8}) */
    0xE000,            /* frame_seg (FIXED at E000 in the card)    */
    4,                 /* window_count (64KB frame)                */
    127,               /* max_page (7-bit page field)              */
    0,                 /* page_bias                                */
    0x80,              /* attr_byte = enable bit OR'd into page    */
    0x00,              /* unmap_value (bit7 clear disables)        */
    COMMIT_NONE, 0,
    1,                 /* readable (page reg returns page|enable)  */
    8,                 /* bus_width: 8-bit PC/XT card              */
    BUS8,              /* slot_compat: native 8-bit                */
    0, 0               /* prog_frame: 0 (fixed), chipset_enable: 0 */
};

/* Everex EV-159 RAM 3000 Deluxe: 8/16-bit EMS card. 86Box `ev159`
 * (ISAMEM_EV159_CARD, always-compiled). High-offset page registers like the
 * EV-165A, but its page FRAME is PROGRAMMED at INIT rather than hardwired -- the
 * capability this board demonstrates. The ODD port of each window
 * (base+(W<<14)+1) carries one bit (bit7) of a 3-bit frame_val, and
 * frame_seg = 0xC400 + (frame_val<<10) -- reachable frames C400..E000 in 16KB
 * steps (isamem.c frame-address table @~404). bd_program_frame() writes that
 * sequence at INIT (it fires ONCE, so it is an INIT-time C helper, not a JIT
 * primitive); the hot map path stays plain EMIT_HIGH_OFFSET. We model the primary
 * 64KB frame at D000 (the board's bank-0 power-on default). The frame-config regs
 * are WRITE-ONLY (isamem ems_in returns 0xFF for odd ports), so the board is
 * disambiguated from the same-base EV-165A/Above Board purely by frame-backing.
 * Dual-bank (a second frame at E000) + >128-page capacity are OPEN FOLLOW-UPS.
 * See docs/re/everex-ev159.md. */
const board_descriptor_t board_everex_ev159 = {
    "Everex EV-159 RAM 3000", EMIT_HIGH_OFFSET,
    0x0258,            /* io_base (default; base2 0x268 = the second bank)   */
    0xD000,            /* frame_seg: PROGRAMMED here at INIT (bank-0 default) */
    4,                 /* window_count (64KB frame)                          */
    127,               /* max_page (7-bit high-offset page; one frame = 2MB) */
    0,                 /* page_bias                                          */
    0x80,              /* attr_byte = enable bit                             */
    0x00,              /* unmap_value                                        */
    COMMIT_NONE, 0,
    1,                 /* readable (page reg reads back; frame regs are W/O) */
    8,                 /* bus_width: the 8-bit XT config we validate         */
    BUS16_FALLBACK,    /* slot_compat: width-configurable, 8-bit fallback    */
    1,                 /* prog_frame: set frame_seg at INIT (the capability) */
    0                  /* chipset_enable: 0                                  */
};

/* AST RAMpage/XT -- as 86Box's always-compiled `rampage` card emulates it (isamem.c
 * ISAMEM_RAMPAGEXT_CARD, USE_ISAMEM_RAMPAGE). NOTE: 86Box models the XT RAMpage as a
 * PLAIN high-offset EMS card (base+(W<<14): even sub-port = page reg `page|0x80`, 7-bit
 * page; @isamem ems_out) -- NOT the absolute-window EEMS register file of the real AST
 * RAMpage 286 (that is board_ast_rampage286, EMIT_AST_RAMPAGE). Base default 0x218,
 * frame HARDCODED at E000 (@isamem:587), 8-bit ISA. This is the VALIDATABLE AST board
 * that closes the "AST 86Box ⚠️" gap (rampage286 can't be run on the emulated card).
 * See docs/re/ast-rampagext.md. */
const board_descriptor_t board_ast_rampagext = {
    "AST RAMpage/XT (86Box model)", EMIT_HIGH_OFFSET,
    0x0218,            /* io_base (default; {208,218,258,268,2A8,2B8,2E8})    */
    0xE000,            /* frame_seg (FIXED at E000 in the 86Box model)        */
    4,                 /* window_count (64KB frame)                          */
    127,               /* max_page (7-bit high-offset page)                   */
    0,                 /* page_bias                                          */
    0x80,              /* attr_byte = enable bit OR'd into page              */
    0x00,              /* unmap_value (bit7 clear disables)                  */
    COMMIT_NONE, 0,
    1,                 /* readable (page reg returns page|enable)            */
    8,                 /* bus_width: 8-bit PC/XT card                        */
    BUS8,              /* slot_compat: native 8-bit                          */
    0, 0               /* prog_frame: 0 (fixed), chipset_enable: 0           */
};

/* BocaRAM/XT -- 86Box's always-compiled `brxt` card (isamem.c ISAMEM_BRXT_CARD).
 * RESOLVES A DOC DISCREPANCY: docs/86BOX_EMS_CARDS.md classed BocaRAM/XT as CONSECUTIVE,
 * but isamem.c gates the consecutive handler SOLELY on Lo-tech (@isamem:842/873) -- every
 * other EMS card, BocaRAM/XT included, uses the high-offset per-window I/O port
 * (base+(W<<14)). So it is EMIT_HIGH_OFFSET, base default 0x268, frame config-selectable
 * D000 (default) / E000 (@isamem BRXT config); 8-bit ISA. Shares base 0x268 with the
 * consecutive PicoMEM but self-selects by decode-attr + frame-backing (D000 vs PicoMEM's
 * E000). See docs/re/boca-ramxt.md. */
const board_descriptor_t board_boca_ramxt = {
    "BocaRAM/XT", EMIT_HIGH_OFFSET,
    0x0268,            /* io_base (default; {208,218,258,268})               */
    0xD000,            /* frame_seg (config default D000; E000 also offered)  */
    4,                 /* window_count (64KB frame)                          */
    127,               /* max_page (7-bit high-offset page)                   */
    0,                 /* page_bias                                          */
    0x80,              /* attr_byte = enable bit OR'd into page              */
    0x00,              /* unmap_value (bit7 clear disables)                  */
    COMMIT_NONE, 0,
    1,                 /* readable (page reg returns page|enable)            */
    8,                 /* bus_width: 8-bit PC/XT card                        */
    BUS8,              /* slot_compat: native 8-bit                          */
    0, 0               /* prog_frame, chipset_enable                         */
};

/* BocaRAM/AT -- 86Box's `brat` card (isamem.c ISAMEM_BRAT_CARD, DEV_BRANCH). The
 * 16-bit AT sibling of BocaRAM/XT: isamem.c routes BRAT through the SAME init/map
 * case as the Intel AboveBoard (@isamem:591), so the page-mapping model is identical
 * high-offset (base+(W<<14), value = page|0x80, bit7 clear disables, register reads
 * back) -- ONLY the bus width differs. This is exactly the Above Board Plus / Plus8
 * relationship (same goldens, bus_width the sole delta), so BRAT reuses BocaRAM/XT's
 * map bytes verbatim. Same config space as the XT: ports {208,218,258,268} (default
 * 0x268), frame D000 (default) / E000, but width defaults selectable 8/16 and the
 * card is a 16-bit AT board. Electrically indistinguishable from BocaRAM/XT by port
 * probe -- auto-detect yields the 8-bit XT (listed first, as Plus8 precedes Plus);
 * BRAT is the explicitly-selected 16-bit variant for a 286. See docs/re/boca-ramat.md. */
const board_descriptor_t board_boca_ramat = {
    "BocaRAM/AT", EMIT_HIGH_OFFSET,
    0x0268,            /* io_base (default; {208,218,258,268})               */
    0xD000,            /* frame_seg (config default D000; E000 also offered)  */
    4,                 /* window_count (64KB frame)                          */
    127,               /* max_page (7-bit high-offset page)                   */
    0,                 /* page_bias                                          */
    0x80,              /* attr_byte = enable bit OR'd into page              */
    0x00,              /* unmap_value (bit7 clear disables)                  */
    COMMIT_NONE, 0,
    1,                 /* readable (page reg returns page|enable)            */
    16,                /* bus_width: 16-bit AT card (the only delta vs XT)    */
    BUS16_FALLBACK,    /* slot_compat: 16-bit card, 8-bit fallback           */
    0, 0               /* prog_frame, chipset_enable                         */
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
    BUS16_ONLY,        /* slot_compat: needs a 16-bit AT slot      */
    0, 0               /* prog_frame, chipset_enable               */
};

/* C&T 82C631 chipset EMS (NEAT/Chips-250/LeAP). RE'd from KTCEMM.SYS's native
 * chipset path (docs/re/ct-neat-82c631.md). The chipset is a *programmable* EMS
 * mapper wired to the 0x22/0x23 config registers: at INIT bd_chipset_enable()
 * detects it (reg 0x6D writable), programs its I/O-window base + page frame via
 * reg 0x6D nibbles, and enables it via reg 0xB0. Once enabled it presents a
 * Kingston-board-compatible I/O window, so the RUNTIME map reuses the already-RE'd,
 * host-tested EMIT_KINGSTON_C631 primitive -- no new map family. We program the
 * conventional base 0x258 + frame D000 (both chosen by us, the driver). BUS16_FALLBACK:
 * NEAT is a 286 chipset but the byte-wide I/O window works on any bus. Host-golden
 * only (86Box has no 82C631 mapper model). base+2 slot-vs-relative encoding is a
 * shared open follow-up with board_kingston (see the RE record). */
const board_descriptor_t board_ct_neat = {
    "C&T 82C631 chipset EMS (NEAT)", EMIT_KINGSTON_C631, /* runtime map = Kingston window */
    0x0258,            /* io_base: programmed into reg 0x6D low nibble (0x208|(5<<4)) */
    0xD000,            /* frame_seg: programmed into reg 0x6D high nibble (nibble 4)  */
    4,                 /* window_count (64KB EMS frame)                               */
    1023,              /* max_page (same 10-bit page reg as the Kingston window)      */
    0,                 /* page_bias                                                   */
    0x00,              /* attr_byte (selector carries no enable bit)                  */
    0xFF,              /* unmap_value: page-low of the 0x3FF disable sentinel         */
    COMMIT_NONE, 0,    /* no per-map commit                                           */
    1,                 /* readable (base+3/+4 read back once enabled)                 */
    16,                /* bus_width                                                   */
    BUS16_ONLY,        /* slot_compat: 286 chipset -- NEVER probe port 0x22 on XT!    */
    0,                 /* prog_frame: 0 -- frame set by bd_chipset_enable, NOT the    */
                       /*             EV-159 odd-port scheme                          */
    1                  /* chipset_enable: run the 0x22/0x23 detect+program+enable     */
};

/* Headland HT12/HT18 chipset EMS -- the FIRST real EMIT_INDEX_DATA family. RE'd from
 * 86Box src/chipset/headland.c (+ HT12MM.SYS) and PROVEN end-to-end on the emulated
 * chipset (docs/re/headland-ht12.md §8: quadt286 poke, FF->A5/5A->FF). Unlike the C&T
 * 82C631 (whose 0x22/0x23 index/data is a config protocol, runtime map = Kingston
 * window), the Headland runtime page-map IS a genuine index/data primitive:
 *   OUT 0x1EE, slot   -- MAR selects one of 64 page-map registers (base+2, byte)
 *   OUT 0x1EC, mr     -- map-register word (base, 16-bit): bit9 enable + page/bank
 * We model io_base as the DATA port (0x1EC); the MAR is base+2 (0x1EE); the CRI
 * config/enable pair is base+1/base+3 (0x1ED/0x1EF: cr[0] bit1 = global EMS-enable,
 * done ONCE at INIT, not on the map hot path). Frame D000 -> page-register slots 28..31.
 * max_page 63 = the 64 extended-memory pages (0x100000..0x1FC000) our mr encoding
 * addresses via banks 2/3. Runtime map = EMIT_INDEX_DATA; the INIT CRI enable is a
 * separate seam (see bd_headland_enable, board_detect.c). BUS16_FALLBACK: a 286 chipset,
 * but the map ports are byte/word I/O. See docs/re/headland-ht12.md. */
const board_descriptor_t board_headland_ht18 = {
    "Headland HT12/HT18 chipset EMS", EMIT_INDEX_DATA,
    0x01EC,            /* io_base = DATA port; MAR = base+2 (0x1EE); CRI = base+1/+3   */
    0xD000,            /* frame_seg (EMS frame -> page-register slots 28..31)          */
    4,                 /* window_count (64KB frame)                                    */
    63,                /* max_page (64 extended-RAM pages, 0x100000..0x1FC000)          */
    0,                 /* page_bias                                                    */
    0x00,              /* attr_byte (enable lives in the mr word, not a val OR)         */
    0x00,              /* unmap_value (unused; unmap writes the full mr=0 word)         */
    COMMIT_NONE, 0,    /* no per-map commit (the 2 OUTs take effect immediately)        */
    1,                 /* readable (MAR + mr read back at 0x1EE/0x1EC)                  */
    16,                /* bus_width: 286 chipset                                       */
    BUS16_ONLY,        /* slot_compat: 286 chipset -- never autodetect on tier-0 XT    */
    0,                 /* prog_frame: fixed (D000)                                      */
    0                  /* chipset_enable: 0 (Headland CRI enable is bd_headland_enable, */
                       /*                 NOT the C&T 0x22/0x23 protocol)              */
};

/* Headland: the UMA page-frame segment -> its base page-register slot (0..63).
 * hl_ems_update maps slot `s` to linear (s+16)<<14, +0x20000 for s>=24 (the
 * 0xC0000-up UMA band). Invert that: a D000 frame -> base slot 28 (windows
 * 28..31 = 0xD0000..0xDC000). Frames must lie in the EMS-mappable range (86Box
 * headland.c passes 0xE0000-0xFFFFF through unmapped), so we model D000. */
static unsigned int headland_base_slot(unsigned int frame_seg)
{
    unsigned long lin = (unsigned long)frame_seg << 4;
    if (lin >= 0xC0000UL)
        return (unsigned int)(((lin - 0x20000UL) >> 14) - 16u);
    return (unsigned int)((lin >> 14) - 16u);
}

/* Headland map-register (mr) word for a logical board page: bit9 (0x200) = the
 * per-page enable; bits8/7 = bank select (we force banks 2/3 = bank_base
 * 0x100000/0x180000, i.e. extended RAM, never conventional bank 0); bits4..0 =
 * 16 KB page within the bank. So page P -> physical 0x100000 + P*0x4000, giving
 * 64 contiguous extended-memory pages. Verified against the headland_emspoke
 * proof (P=1 -> mr low byte 0x01, phys 0x104000). */
static unsigned int headland_mr(unsigned int page)
{
    return 0x0300u | (page & 0x1Fu) | ((page & 0x20u) << 2);
}

/*--- Fragment synthesizer ----------------------------------------------------*
 * The one engine behind every family's map/unmap primitive: copy the role's
 * byte template, then compute each slot's value from (descriptor, window,
 * page) and poke it over the sentinel offset the build-time scanner recorded.
 * The templates carry the exact legacy encodings (PUSHF/CLI ... POPF/RET,
 * IF-preserving, near RET) -- test_ems_board.c's golden vectors are the
 * anchors that this equivalence never drifts. Returns bytes written, or 0 for
 * an unknown role/value-id (callers do the range checks). */
static size_t frag_synthesize(int role, const board_descriptor_t *bd,
                              unsigned char window, unsigned int page,
                              unsigned char *buf)
{
    const frag_shape_t  *sh;
    const unsigned char *vids;
    unsigned int i, v;

    if (role < 0 || role >= FRAG_ROLE_COUNT) return 0;
    sh   = &frag_shapes[frag_role_shape[role]];
    vids = frag_role_vids[role];

    for (i = 0; i < sh->len; i++) buf[i] = sh->bytes[i];

    for (i = 0; i < sh->nslots; i++) {
        switch (vids[i]) {
        case VID_PORT_CONSEC:    v = bd->io_base + window;                        break;
        case VID_PORT_HIGHOFF:   v = bd->io_base | ((unsigned int)window << 14);  break;
        case VID_PORT_COMMIT:    v = bd->commit_port;                             break;
        case VID_VAL_PAGEBIAS:   v = (unsigned char)(page + bd->page_bias);       break;
        case VID_VAL_PAGEATTR:   v = (page | bd->attr_byte) & 0xFFu;              break;
        case VID_VAL_UNMAP:      v = bd->unmap_value;                             break;
        case VID_PORT_KSEL:      v = bd->io_base + 2u;                            break;
        case VID_KWIN:           v = window & 0x3Fu;                              break;
        case VID_KPAGE_LO:       v = page & 0xFFu;                                break;
        case VID_KPAGE_HI:       v = (page >> 8) & 0x83u;  /* KTCEMM @1773 */     break;
        case VID_CONST_FF:       v = 0xFFu;   /* Kingston unmap page 3FFh lo */   break;
        case VID_CONST_03:       v = 0x03u;   /* Kingston unmap page 3FFh hi */   break;
        case VID_PORT_ASTMAP:    v = bd->io_base | RAMPAGE_BANK_MAP;              break;
        case VID_AST_WINSEL:     v = RAMPAGE_WIN_SELECT(window);                  break;
        case VID_AST_ATTR:       v = bd->attr_byte;                               break;
        case VID_PORT_ASTBASE:   v = bd->io_base;                                 break;
        case VID_AST_PAGEREG:    v = RAMPAGE_PAGE_REG(page);                      break;
        case VID_PORT_ASTCOMMIT: v = bd->io_base | RAMPAGE_BANK_ENABLE
                                                 | RAMPAGE_COMMIT_OFF;            break;
        case VID_PORT_HL_MAR:    v = bd->io_base + 2u;   /* Headland MAR 0x1EE */ break;
        case VID_HL_MARVAL:      v = headland_base_slot(bd->frame_seg) + window;  break;
        case VID_PORT_HL_DATA:   v = bd->io_base;        /* Headland data 0x1EC*/ break;
        case VID_HL_PAGE:        v = headland_mr(page);                          break;
        case VID_HL_UNMAP:       v = 0x0000u;   /* mr=0 -> bit9 clear, disabled */ break;
        default:                 return 0;
        }
        buf[sh->slots[i].off] = (unsigned char)(v & 0xFFu);
        if (sh->slots[i].kind == FRAG_KIND_IMM16)
            buf[sh->slots[i].off + 1] = (unsigned char)((v >> 8) & 0xFFu);
    }
    return sh->len;
}

/* (The high-offset, consecutive, Kingston, and AST encodings live in the
 * frag/ templates; the per-family value math is frag_synthesize's VID_*
 * switch above. The legacy hand-encoded EMIT_BYTE bodies were retired
 * 2026-07-02 after a 204/204 byte-parity run -- test_frag_parity.c keeps the
 * captured golden vectors as the permanent anchors.) */

size_t bd_synthesize_map(const board_descriptor_t *bd, unsigned char *buf,
                         unsigned char window, unsigned int page)
{
    /* Range checks hoisted from the legacy per-family emitters; identical
     * outcomes (the AST descriptor's 64/511 equals jit.c's RAMPAGE_MAX_*). */
    if (window >= bd->window_count) return 0;
    if (page > bd->max_page) return 0;

    switch (bd->emitter) {
    case EMIT_AST_RAMPAGE:
        return frag_synthesize(R_MAP_AST, bd, window, page, buf);
    case EMIT_CONSECUTIVE:
        return frag_synthesize(bd->commit == COMMIT_PER_MAP
                                   ? R_MAP_CONSEC_COMMIT : R_MAP_CONSEC,
                               bd, window, page, buf);
    case EMIT_HIGH_OFFSET:
        return frag_synthesize(R_MAP_HIGHOFF, bd, window, page, buf);
    case EMIT_KINGSTON_C631:
        return frag_synthesize(R_MAP_KINGSTON, bd, window, page, buf);
    case EMIT_INDEX_DATA:
        return frag_synthesize(R_MAP_INDEXDATA, bd, window, page, buf);
    default:
        return 0;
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
/* Patch-in-place (Workstream B of the pktdrv adoption): re-apply ONLY the
 * page-value slots of a previously bd_synthesize_map'd buffer, so a per-page
 * walk (the windowed Move's <=16 KB chunks) re-synthesizes 2-3 bytes instead
 * of the whole primitive on families the direct-OUT fast path declines
 * (AST, Kingston). Caller contract: `buf` holds a map primitive synthesized
 * for the SAME (bd, window); only the page changes. Returns 1, or 0 when the
 * page is out of range (buffer untouched).
 *
 * SMC invariant: re-patching an already-executed buffer is self-modifying
 * code. The indirect CALL into the buffer is itself the prefetch-flushing
 * jump on 286-486, and P6+ snoops SMC -- callers MUST keep the
 * call-through-pointer-per-invocation contract and never fall through into
 * the buffer. */
int bd_page_repatch(const board_descriptor_t *bd, unsigned char *buf,
                    unsigned int page)
{
    const frag_shape_t  *sh;
    const unsigned char *vids;
    unsigned int i, v, role;

    if (page > bd->max_page) return 0;

    switch (bd->emitter) {
    case EMIT_AST_RAMPAGE:   role = R_MAP_AST;      break;
    case EMIT_CONSECUTIVE:   role = (bd->commit == COMMIT_PER_MAP)
                                        ? R_MAP_CONSEC_COMMIT : R_MAP_CONSEC; break;
    case EMIT_HIGH_OFFSET:   role = R_MAP_HIGHOFF;  break;
    case EMIT_KINGSTON_C631: role = R_MAP_KINGSTON; break;
    case EMIT_INDEX_DATA:    role = R_MAP_INDEXDATA; break;
    default:                 return 0;
    }

    sh   = &frag_shapes[frag_role_shape[role]];
    vids = frag_role_vids[role];
    for (i = 0; i < sh->nslots; i++) {
        switch (vids[i]) {
        case VID_VAL_PAGEBIAS: v = (unsigned char)(page + bd->page_bias);  break;
        case VID_VAL_PAGEATTR: v = (page | bd->attr_byte) & 0xFFu;         break;
        case VID_KPAGE_LO:     v = page & 0xFFu;                           break;
        case VID_KPAGE_HI:     v = (page >> 8) & 0x83u;                    break;
        case VID_AST_PAGEREG:  v = RAMPAGE_PAGE_REG(page);                 break;
        case VID_HL_PAGE:      v = headland_mr(page);                      break;
        default:               continue;             /* not a page slot */
        }
        buf[sh->slots[i].off] = (unsigned char)(v & 0xFFu);
        if (sh->slots[i].kind == FRAG_KIND_IMM16)
            buf[sh->slots[i].off + 1] = (unsigned char)((v >> 8) & 0xFFu);
    }
    return 1;
}

size_t bd_synthesize_unmap(const board_descriptor_t *bd, unsigned char *buf,
                           unsigned char window)
{
    if (window >= bd->window_count) return 0;

    switch (bd->emitter) {
    case EMIT_KINGSTON_C631:                         /* 3-write base+2/+3/+4 unmap */
        return frag_synthesize(R_UNMAP_KINGSTON, bd, window, 0, buf);
    case EMIT_INDEX_DATA:                            /* MAR select + mr=0 (bit9 clear) */
        return frag_synthesize(R_UNMAP_INDEXDATA, bd, window, 0, buf);
    case EMIT_CONSECUTIVE:
        return frag_synthesize(bd->commit == COMMIT_PER_MAP
                                   ? R_UNMAP_CONSEC_COMMIT : R_UNMAP_CONSEC,
                               bd, window, 0, buf);
    case EMIT_HIGH_OFFSET:
        return frag_synthesize(R_UNMAP_HIGHOFF, bd, window, 0, buf);
    default:
        return 0;   /* AST: not emitted here (disables via its control bank) */
    }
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
    if ((seg & 0x03FFu) != 0u) return -1;            /* must be 16 KB-aligned */
    switch (bd->emitter) {
    case EMIT_AST_RAMPAGE:
        /* window = seg_hi >> 2 = seg >> 10  (0xD000 -> 52) */
        return (int)(seg >> 10);
    case EMIT_CONSECUTIVE:
    case EMIT_HIGH_OFFSET:
    case EMIT_KINGSTON_C631:
    case EMIT_INDEX_DATA: {                           /* all map a UMA frame    */
        unsigned int w;
        if (seg < bd->frame_seg) return -1;
        w = (seg - bd->frame_seg) / 0x400u;          /* 16 KB = 0x400 paragraphs */
        return (w < (unsigned int)bd->window_count) ? (int)w : -1;
    }
    default:
        return -1;
    }
}

/* Link-time constant table of all board descriptors (relocated automatically
 * when the EMS blob is moved/copied) so g_det can store a 1-based ID instead
 * of a runtime near pointer that would go stale across /EMSHIGH relocation. */
static const board_descriptor_t *const g_bd_id_table[] = {
    &board_ems5150t,
    &board_lotech_2mb,
    &board_picomem_ems,
    &board_above_board_plus8,
    &board_above_board_plus,
    &board_everex_ev165a,
    &board_everex_ev159,
    &board_ast_rampagext,
    &board_boca_ramxt,
    &board_boca_ramat,
    &board_ast_rampage286,
    &board_kingston_ktm16at,
    &board_ct_neat,
    &board_headland_ht18
};
#define BD_ID_COUNT ((unsigned int)(sizeof(g_bd_id_table) / sizeof(g_bd_id_table[0])))

unsigned char bd_to_id(const board_descriptor_t *bd)
{
    unsigned int i;
    if (bd == 0) return 0u;
    for (i = 0u; i < BD_ID_COUNT; i++) {
        if (g_bd_id_table[i] == bd) return (unsigned char)(i + 1u);
    }
    return 0u;
}

const board_descriptor_t *bd_by_id(unsigned char id)
{
    if (id == 0u || (unsigned int)id > BD_ID_COUNT) return 0;
    return g_bd_id_table[id - 1u];
}
