/*============================================================================
 * board.h - Expansion-board descriptor + descriptor-driven map emitter
 *
 * One data struct describes any bank-switched EMS card; the emitter family
 * selects how a (window, page) pair becomes register writes. The AST family
 * reuses the byte-verified synthesize_map_page() from jit.c; the consecutive
 * family covers the Lo-tech/smbaker/PicoMEM clone universe.
 *============================================================================*/

#ifndef BOARD_H
#define BOARD_H

#include <stddef.h>
#include "rampage.h"   /* RampageConfig, synthesize_map_page */

typedef enum {
    EMIT_CONSECUTIVE,  /* port = base + W           (Lo-tech, smbaker, PicoMEM)   */
    EMIT_HIGH_OFFSET,  /* port = base | (W << 14); OUT page|enable  (Intel Above   */
                       /*   Board Plus family; value = page# | attr_byte (0x80))   */
    EMIT_AST_RAMPAGE,  /* window-bank + page-reg + commit (AST EEMS family)        */
    EMIT_INDEX_DATA,   /* index port selects W, data port = page  - TODO           */
    EMIT_KINGSTON_C631 /* Kingston/C&T 82C631 add-in: OUT base+2,window; base+3,   */
                       /*   page_lo; base+4,page_hi&83h (KTCEMM.SYS @1744h). map +  */
                       /*   unmap (page 0x3FF) + probe (base+5 enable) all RE'd.    */
} emitter_family_t;

typedef enum {
    COMMIT_NONE,        /* writes take effect immediately (Lo-tech)               */
    COMMIT_ENABLE_ONCE, /* one-time enable at init (smbaker: OUT base+4, 1)        */
    COMMIT_PER_MAP      /* commit after every map (AST: OUT base|0x4001, 1)        */
} commit_model_t;

/* 8-bit-slot eligibility. The tier-0 provider serves EMS only on an 8-bit slot,
 * so it must decline a card that needs a 16-bit AT slot (and advise the user). */
typedef enum {
    BUS8,            /* native 8-bit card; works in any slot                      */
    BUS16_FALLBACK,  /* 16-bit card with an 8-bit mode (slot-detect/jumper)       */
    BUS16_ONLY       /* true 16-bit card; needs a 16-bit AT slot                  */
} slot_compat_t;

typedef struct board_descriptor {
    const char       *name;
    emitter_family_t  emitter;
    unsigned int      io_base;       /* DIP/configured base port                  */
    unsigned int      frame_seg;     /* page-frame segment (consecutive families) */
    unsigned char     window_count;  /* mappable windows (4 for 3.2; up to 64)    */
    unsigned int      max_page;      /* highest valid physical page               */
    unsigned char     page_bias;     /* added to page number (0; some boards 0x80)*/
    unsigned char     attr_byte;     /* mapping attribute (AST -> BASE|0xC001)     */
    unsigned char     unmap_value;   /* value to disable a window (0xFF clones)    */
    commit_model_t    commit;
    unsigned int      commit_port;   /* base+4 (enable-once) | base|0x4001 (AST)   */
    unsigned char     readable;      /* registers read back?                      */
    unsigned char     bus_width;     /* EMS-window data path: 8 or 16. Metadata    */
                                     /* only -- mapping regs are 8-bit either way. */
                                     /* The 8-vs-16 pair is the standing test gate.*/
    unsigned char     slot_compat;   /* slot_compat_t: 8-bit-slot eligibility      */
    unsigned char     prog_frame;    /* 1 = the page frame is PROGRAMMED at INIT via */
                                     /* the odd-port frame-config scheme (Everex     */
                                     /* EV-159), not hardwired. bd_program_frame()   */
                                     /* sets frame_seg before the frame is used.     */
                                     /* 0 (default/zero-fill) = fixed frame.         */
    unsigned char     chipset_enable;/* 1 = a motherboard-chipset EMS mapper that    */
                                     /* must be DETECTED + PROGRAMMED + ENABLED at   */
                                     /* INIT via the 0x22/0x23 index/data config     */
                                     /* registers (C&T 82C631: reg 0x6D frame|base,  */
                                     /* reg 0xB0 enable) before its runtime I/O       */
                                     /* window serves EMS. bd_chipset_enable() does   */
                                     /* it; the map then reuses EMIT_KINGSTON_C631.   */
                                     /* 0 (default/zero-fill) = a fixed add-in board. */
} board_descriptor_t;

/* Filled descriptors (board.c) */
extern const board_descriptor_t board_ast_rampage286;
extern const board_descriptor_t board_lotech_2mb;
extern const board_descriptor_t board_picomem_ems;
/* Intel Above Board Plus family: identical register model, differ only in the
 * EMS-window bus width (16 vs 8). One emitter; the two descriptors are the open
 * 8-bit-behavior gate (see PLUS16_COMPARISON.md / aboveboard-analysis). */
extern const board_descriptor_t board_above_board_plus;   /* 16-bit ISA */
extern const board_descriptor_t board_above_board_plus8;  /*  8-bit ISA */
/* Micro Mainframe EMS-5150(T): 8-bit PC/XT EMS card 86Box emulates (`ems5150`).
 * The one tier-0 board with an emulated end-to-end validation path. */
extern const board_descriptor_t board_ems5150t;

/* Everex Maxi Magic EV-165A: 8-bit PC/XT EMS card 86Box emulates (`ev165a`,
 * always-compiled). High-offset, fixed E000 frame, base 0x258 -- an ems5150 twin,
 * end-to-end validatable on the glabios harness. See docs/re/everex-ev165a.md. */
extern const board_descriptor_t board_everex_ev165a;

/* Everex EV-159 RAM 3000: 8/16-bit EMS card 86Box emulates (`ev159`,
 * always-compiled). High-offset, but its frame is PROGRAMMED at INIT via the
 * odd-port frame-config scheme (bd_program_frame); we model bank-0 at D000. See
 * docs/re/everex-ev159.md. */
extern const board_descriptor_t board_everex_ev159;

/* AST RAMpage/XT (86Box `rampage`) + BocaRAM/XT (86Box `brxt`): both always-compiled
 * 8-bit cards 86Box emulates as PLAIN EMIT_HIGH_OFFSET (base+(W<<14), page|0x80). AST
 * RAMpage/XT (0x218, frame E000) is the VALIDATABLE AST board -- distinct from the
 * absolute-window board_ast_rampage286 (86Box models only the XT variant); it closes the
 * "AST 86Box ⚠️" gap. BocaRAM/XT (0x268, frame D000) resolves a doc discrepancy (it is
 * high-offset, not consecutive -- consecutive is Lo-tech-only in isamem.c). See
 * docs/re/ast-rampagext.md + docs/re/boca-ramxt.md. */
extern const board_descriptor_t board_ast_rampagext;
extern const board_descriptor_t board_boca_ramxt;
extern const board_descriptor_t board_boca_ramat;

/* Program a prog_frame board's page frame at INIT (Everex EV-159 odd-port scheme).
 * A no-op for fixed-frame boards. Idempotent; INIT-only (the frame is a hardware
 * latch that persists after the detect code is reclaimed). */
void bd_program_frame(const board_descriptor_t *bd);

/* Kingston KTM-16AT ("ATaboard!"): 16-bit AT board, CHIPS P82C631 EMS controller,
 * hardware LIM EMS 4.0 on 286/386SX. Register model fully RE'd from KTCEMM.SYS as the
 * EMIT_KINGSTON_C631 family (Kingston/C&T base+2 select / base+3 page-lo / base+4
 * page-hi mapper, NOT high-offset). map + unmap (page 0x3FF) + a base+5-enable probe
 * are all implemented and host-tested, and the board is now in the bd_detect table
 * (BUS16_ONLY, so recognized on 286+ only). See docs/EMS_BOARD_CATALOG.md §4.1. */
extern const board_descriptor_t board_kingston_ktm16at;

/* C&T 82C631 chipset EMS (NEAT/Chips-250/LeAP motherboards). RE'd from KTCEMM.SYS's
 * NATIVE chipset path: the 0x22/0x23 index/data registers are used ONLY at INIT to
 * detect the chipset (reg 0x6D writable), program its EMS I/O-window base + page frame
 * (reg 0x6D nibbles: frame_seg = 0xC000|((6D&0xF0)<<6), base = 0x208|((6D&0x0F)<<4)),
 * and enable it (reg 0xB0 = (base>>4)|0xC0). Once enabled the 82C631 exposes a
 * Kingston-board-compatible I/O window, so the runtime map REUSES EMIT_KINGSTON_C631 --
 * NOT a new index/data map family. bd_chipset_enable() runs the INIT protocol.
 * Host-golden only (no 86Box 82C631 mapper model). See docs/re/ct-neat-82c631.md. */
extern const board_descriptor_t board_ct_neat;

/* Headland HT12/HT18 chipset EMS -- the FIRST real EMIT_INDEX_DATA family (the C&T
 * 82C631 above uses index/data only for config; its runtime map is a Kingston window).
 * The Headland runtime page-map IS index/data: OUT 0x1EE,slot (MAR select) / OUT
 * 0x1EC,mr (map-register word, bit9=enable). io_base models the data port (0x1EC);
 * MAR = base+2; the CRI config/enable pair is base+1/base+3 (cr[0] bit1 = EMS-enable,
 * set once at INIT). RE'd from 86Box headland.c + HT12MM.SYS and PROVEN end-to-end on
 * the emulated chipset (docs/re/headland-ht12.md §8). See docs/re/headland-ht12.md. */
extern const board_descriptor_t board_headland_ht18;

/* Detect + program + enable a chipset_enable board (C&T 82C631) via 0x22/0x23 at INIT.
 * Returns 1 if the chipset was found and its EMS window programmed+enabled at
 * bd->io_base / bd->frame_seg, 0 if absent (probe restores reg 0x6D, programs nothing).
 * A no-op returning 0 for non-chipset descriptors. INIT-only; I/O seam, host-testable. */
int bd_chipset_enable(const board_descriptor_t *bd);

/* Relocation-safe descriptor IDs (1..N; 0 = NULL). Used by ems_provider.c so
 * g_det stores a small integer instead of an un-relocated runtime near ptr. */
unsigned char             bd_to_id(const board_descriptor_t *bd);
const board_descriptor_t *bd_by_id(unsigned char id);

/* Descriptor-driven emitter: write the map primitive into buf, return its
 * length, or 0 on out-of-range / unimplemented family. */
size_t bd_synthesize_map(const board_descriptor_t *bd, unsigned char *buf,
                         unsigned char window, unsigned int page);

/* Native window index for an absolute UMA segment, or -1 if unmappable. */
int bd_window_for_seg(const board_descriptor_t *bd, unsigned int seg);

/* Direct-OUT fast path for the single-OUT families (consecutive w/o commit,
 * high-offset): fills port/val for one `OUT DX, AL` and returns 1, or 0 if the
 * board needs the full emitter. Lets the hot map path skip the JIT round-trip;
 * encoding matches bd_synthesize_map (verified in test_ems_board.c). */
int bd_map_io(const board_descriptor_t *bd, unsigned char window, unsigned int page,
              unsigned int *port, unsigned int *val);

/* Disable a window: write the descriptor's unmap_value to its bank port. The
 * manager calls this whenever a window goes to EMS_NIL (unmap / restore of an
 * originally-unmapped window) so the hardware tracks the manager's map state.
 * bd_synthesize_unmap emits the IF-preserving primitive (0 if out-of-range or an
 * unsupported family); bd_unmap_io is the single-OUT fast-path twin (1 + port/val
 * when eligible, else 0). Encodings match (verified in test_ems_board.c). */
size_t bd_synthesize_unmap(const board_descriptor_t *bd, unsigned char *buf,
                           unsigned char window);
int bd_unmap_io(const board_descriptor_t *bd, unsigned char window,
                unsigned int *port, unsigned int *val);

/* Patch-in-place: re-apply only the PAGE-value slots of a buffer previously
 * filled by bd_synthesize_map for the same (bd, window) -- the per-chunk
 * re-bank of a windowed walk becomes a 1-3 byte repatch instead of a full
 * re-synthesis on the families the direct-OUT fast path declines. The caller
 * must invoke the buffer via an indirect call every time (that call is the
 * SMC prefetch flush on 286-486). Returns 1, or 0 if page is out of range. */
int bd_page_repatch(const board_descriptor_t *bd, unsigned char *buf,
                    unsigned int page);

/*--- run-time board recognition (board_detect.c) ---------------------------*
 * The probe + selector live here, called from INIT (reclaimed init code) to
 * decide whether to provision EMS at all. All hardware access is through the
 * io_read_byte/io_write_byte seam, so the logic is host-testable.            */

/* Is bd usable on a slot at this CPU tier? tier 0 = 8-bit slot (declines a
 * BUS16_ONLY card); tier >= 1 accepts any. */
int bd_slot_eligible(const board_descriptor_t *bd, int tier);

/* INIT-only UMA exclusion list for board_detect.c / pin paths (/EXCLUDE=). */
void bd_excl_clear(void);
void bd_excl_add(unsigned int lo, unsigned int hi);
int  bd_frame_excluded(unsigned int frame_seg);

/* Non-destructive presence probe: round-trips two distinct pages through the
 * window-0 page register and checks the read-back, then unmaps. Returns 1 if a
 * board answering bd's register model is present at bd->io_base, else 0.
 * Only the readable consecutive/high-offset families are probed this way. */
int bd_probe(const board_descriptor_t *bd);

/* Walk the tier-0 candidate table; return the first descriptor that is
 * slot-eligible for `tier` AND whose probe succeeds, or NULL if none. */
const board_descriptor_t *bd_detect(int tier);

/* Count the board's INSTALLED 16 KB pages (vs the descriptor's max_page
 * ceiling): walk window 0, map each page, round-trip a page-keyed signature
 * through the UMA frame. A populated page survives; an unpopulated one reads
 * open bus (the board disables the window past its size) -- the walk stops at
 * the first gap. An anchor re-read of page 0 catches boards that wrap-alias
 * rather than float. Restores window 0 to unmapped. Returns the installed page
 * count, or 0 for a non-probeable family (AST/index-data) or no usable frame --
 * the caller then falls back to the descriptor ceiling. The auto API-level
 * decision (ems_detect_level) keys off this so a partially-stuffed board gets
 * lean EMS 3.2. INIT-only; reaches RAM solely via the bd_mem_* seam. */
unsigned int bd_count_pages(const board_descriptor_t *bd);

#endif /* BOARD_H */
