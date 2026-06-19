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
    0                  /* readable: status bit only                */
};

/* Lo-tech 2MB EMS: base 0x260, 4 windows in a 64KB frame at E000h,
 * raw page number 0..127, no commit, write-only registers. */
const board_descriptor_t board_lotech_2mb = {
    "Lo-tech 2MB EMS", EMIT_CONSECUTIVE,
    0x0260, 0xE000, 4, 127, 0, 0x00, 0xFF,
    COMMIT_NONE, 0, 0
};

/* PicoMEM (EMS mode): Lo-tech-compatible but base 0x268, frame D000/E000,
 * up to 256 pages, readable registers. */
const board_descriptor_t board_picomem_ems = {
    "PicoMEM (EMS)", EMIT_CONSECUTIVE,
    0x0268, 0xE000, 4, 255, 0, 0x00, 0xFF,
    COMMIT_NONE, 0, 1  /* readable */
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
    default:
        return 0;   /* EMIT_HIGH_OFFSET / EMIT_INDEX_DATA not yet implemented */
    }
}

int bd_window_for_seg(const board_descriptor_t *bd, unsigned int seg)
{
    switch (bd->emitter) {
    case EMIT_AST_RAMPAGE:
        /* window = seg_hi >> 2 = seg >> 10  (0xD000 -> 52) */
        return (int)(seg >> 10);
    case EMIT_CONSECUTIVE: {
        unsigned int w;
        if (seg < bd->frame_seg) return -1;
        w = (seg - bd->frame_seg) / 0x400u;          /* 16 KB = 0x400 paragraphs */
        return (w < (unsigned int)bd->window_count) ? (int)w : -1;
    }
    default:
        return -1;
    }
}
