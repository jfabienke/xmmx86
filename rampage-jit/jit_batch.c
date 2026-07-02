/* ========================================================================
 * jit_batch.c - AST RAMpage! 286 batch context-swap emitter (split from jit.c)
 *
 * synthesize_batch_context_swap lives here, apart from the per-map emitter in
 * jit.c, because nothing in the resident driver calls it: the tier-0 EMS blob
 * maps one window per call (synthesize_map_page / the board.c emitters) and the
 * XMS tiers don't use the board JIT at all. Only the host bench/test (main.c)
 * exercises the batch path, so keeping it in its own module stops it from
 * riding into the resident EMS image via whole-object linking of jit.c.
 *
 * Build (host verify):  cc -c jit_batch.c   (linked only by main.c / bench)
 * ======================================================================== */

#include "rampage.h"

#define EMIT_BYTE(b)  do { buffer[ptr++] = (uint8_t)(b); } while (0)
#define EMIT_WORD(w)  do {                                       \
        buffer[ptr++] = (uint8_t)((uint16_t)(w) & 0xFFu);        \
        buffer[ptr++] = (uint8_t)(((uint16_t)(w) >> 8) & 0xFFu); \
    } while (0)

/* ------------------------------------------------------------------------
 * synthesize_batch_context_swap
 *   Emits a loop that walks a packed table at DS:SI (4 bytes/window:
 *   [win<<2][attr][page_reg lo][page_reg hi]) and programs each window with a
 *   per-window commit (the proven-safe pattern; REMM commits per page and
 *   never batches behind a single trailing commit - see docs HW-IF 10.1).
 *   Caller sets SI -> table, runs the block; CX is set by the block.
 *   Returns bytes written, or 0 if window_count is out of range.
 * ---------------------------------------------------------------------- */
size_t synthesize_batch_context_swap(uint8_t *buffer, const RampageConfig *config,
                                     size_t window_count)
{
    size_t ptr = 0;
    size_t loop_top, next_ip;
    int    displacement;             /* 16-bit signed on the DOS target */

    uint16_t port_map    = config->base_port | RAMPAGE_BANK_MAP;
    uint16_t port_base   = config->base_port;
    uint16_t port_commit = config->base_port | RAMPAGE_BANK_ENABLE
                                             | RAMPAGE_COMMIT_OFF;

    if (window_count == 0 || window_count > (RAMPAGE_MAX_WINDOW + 1))
        return 0;

    EMIT_BYTE(0x9C);                 /* PUSHF */
    EMIT_BYTE(0xFA);                 /* CLI   */

    EMIT_BYTE(0xB9); EMIT_WORD(window_count);   /* MOV CX, window_count */

    loop_top = ptr;                              /* <-- LOOP target */

    /* 1. window select */
    EMIT_BYTE(0xBA); EMIT_WORD(port_map);   /* MOV DX, port_map */
    EMIT_BYTE(0xAC);                            /* LODSB (AL = win<<2) */
    EMIT_BYTE(0xEE);                            /* OUT DX, AL */

    /* 2. attribute */
    EMIT_BYTE(0x42);                            /* INC DX (-> 0xC001) */
    EMIT_BYTE(0xAC);                            /* LODSB (AL = attr) */
    EMIT_BYTE(0xEE);                            /* OUT DX, AL */

    /* 3. physical page (16-bit) */
    EMIT_BYTE(0xBA); EMIT_WORD(port_base);  /* MOV DX, BASE */
    EMIT_BYTE(0xAD);                            /* LODSW (AX = (P<<2)|2) */
    EMIT_BYTE(0xEF);                            /* OUT DX, AX */

    /* 4. per-window commit (REMM-proven; no batch latch assumed) */
    EMIT_BYTE(0xBA); EMIT_WORD(port_commit); /* MOV DX, port_commit */
    EMIT_BYTE(0xB0); EMIT_BYTE(0x01);           /* MOV AL, 1 */
    EMIT_BYTE(0xEE);                            /* OUT DX, AL */

    /* 5. LOOP back to loop_top, displacement computed from the actual body */
    EMIT_BYTE(0xE2);                            /* LOOP rel8 */
    next_ip = ptr + 1;                          /* IP after the rel8 byte */
    displacement = (int)loop_top - (int)next_ip;
    EMIT_BYTE(displacement);     /* = 0xEB (-21): 19-byte body + 2-byte LOOP */

    EMIT_BYTE(0x9D);                 /* POPF */
    EMIT_BYTE(0xC3);                 /* RET (near) */

    return ptr;
}
