/* ========================================================================
 * jit.c - Runtime code-generation engine for the AST RAMpage! 286
 *
 * Synthesizes branchless real-mode primitives that program the RAMpage 286
 * mapping ASIC directly. Each emitter writes hardcoded immediate opcodes into
 * a caller-supplied buffer (no dynamic allocation) and returns the length.
 *
 * Build (DOS target):  wcc -ms -0 -s -fo=jit.obj jit.c
 * Build (host verify):  cc -c jit.c    (portable C; see main.c / host_test.sh)
 *
 * Verified register encodings (REMM.SYS v4.31, see docs/HARDWARE_INTERFACE.md):
 *   BASE|0xC000 <- window_idx << 2     (window select)
 *   BASE|0xC001 <- attribute byte
 *   BASE        <- (P << 2) | 2        (physical DRAM page, bit1 = active)
 *   BASE|0x4001 <- 1                   (commit / enable)
 * ======================================================================== */

#include "rampage.h"

#define EMIT_BYTE(b)  do { buffer[ptr++] = (uint8_t)(b); } while (0)
#define EMIT_WORD(w)  do {                                       \
        buffer[ptr++] = (uint8_t)((uint16_t)(w) & 0xFFu);        \
        buffer[ptr++] = (uint8_t)(((uint16_t)(w) >> 8) & 0xFFu); \
    } while (0)

/* ------------------------------------------------------------------------
 * synthesize_map_page
 *   Emits a primitive that maps logical window `window_idx` (16 KB slot,
 *   0..63) to physical DRAM page `physical_page` (0..511) and commits it.
 *   Caller IF is preserved (PUSHF/CLI ... POPF); ends in near RET.
 *   Returns bytes written, or 0 if an argument is out of range.
 * ---------------------------------------------------------------------- */
size_t synthesize_map_page(uint8_t *buffer, const RampageConfig *config,
                           uint8_t window_idx, uint16_t physical_page)
{
    size_t   ptr = 0;
    uint8_t  win_select_val;
    uint16_t page_reg_val;
    uint16_t port_map, port_base, port_commit;

    if (window_idx > RAMPAGE_MAX_WINDOW || physical_page > RAMPAGE_MAX_PAGE)
        return 0;

    win_select_val = RAMPAGE_WIN_SELECT(window_idx);   /* window_idx << 2     */
    page_reg_val   = RAMPAGE_PAGE_REG(physical_page);  /* (P<<2)|2, 9-bit     */

    port_map    = config->base_port | RAMPAGE_BANK_MAP;                 /* |0xC000 */
    port_base   = config->base_port;                                    /*  BASE   */
    port_commit = config->base_port | RAMPAGE_BANK_ENABLE
                                    | RAMPAGE_COMMIT_OFF;               /* |0x4001 */

    EMIT_BYTE(0x9C);                 /* PUSHF                 save caller IF   */
    EMIT_BYTE(0xFA);                 /* CLI                   lock the sequence */

    /* 1. window select -> BASE|0xC000 */
    EMIT_BYTE(0xBA); EMIT_WORD(port_map);   /* MOV DX, port_map */
    EMIT_BYTE(0xB0); EMIT_BYTE(win_select_val); /* MOV AL, win<<2 */
    EMIT_BYTE(0xEE);                            /* OUT DX, AL */

    /* 2. attribute -> BASE|0xC001 */
    EMIT_BYTE(0x42);                            /* INC DX (-> 0xC001) */
    EMIT_BYTE(0xB0); EMIT_BYTE(config->attribute_byte); /* MOV AL, attr */
    EMIT_BYTE(0xEE);                            /* OUT DX, AL */

    /* 3. physical DRAM page -> BASE (16-bit) */
    EMIT_BYTE(0xBA); EMIT_WORD(port_base);  /* MOV DX, BASE */
    EMIT_BYTE(0xB8); EMIT_WORD(page_reg_val);   /* MOV AX, (P<<2)|2 */
    EMIT_BYTE(0xEF);                            /* OUT DX, AX */

    /* 4. commit / enable -> BASE|0x4001 */
    EMIT_BYTE(0xBA); EMIT_WORD(port_commit); /* MOV DX, port_commit */
    EMIT_BYTE(0xB0); EMIT_BYTE(0x01);           /* MOV AL, 1 */
    EMIT_BYTE(0xEE);                            /* OUT DX, AL */

    EMIT_BYTE(0x9D);                 /* POPF                  restore caller IF */
    EMIT_BYTE(0xC3);                 /* RET  (near)                             */

    return ptr;
}

/* synthesize_batch_context_swap moved to jit_batch.c: the resident driver never
 * batches (one map per call), so keeping it separate stops whole-object linking
 * of jit.c from dragging it into the tier-0 EMS image. The host bench (main.c)
 * links jit_batch.c. */
