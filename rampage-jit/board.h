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
    EMIT_INDEX_DATA    /* index port selects W, data port = page  - TODO           */
} emitter_family_t;

typedef enum {
    COMMIT_NONE,        /* writes take effect immediately (Lo-tech)               */
    COMMIT_ENABLE_ONCE, /* one-time enable at init (smbaker: OUT base+4, 1)        */
    COMMIT_PER_MAP      /* commit after every map (AST: OUT base|0x4001, 1)        */
} commit_model_t;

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

/* Descriptor-driven emitter: write the map primitive into buf, return its
 * length, or 0 on out-of-range / unimplemented family. */
size_t bd_synthesize_map(const board_descriptor_t *bd, unsigned char *buf,
                         unsigned char window, unsigned int page);

/* Native window index for an absolute UMA segment, or -1 if unmappable. */
int bd_window_for_seg(const board_descriptor_t *bd, unsigned int seg);

#endif /* BOARD_H */
