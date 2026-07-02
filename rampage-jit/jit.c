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
#include "board.h"

/* ------------------------------------------------------------------------
 * synthesize_map_page
 *   Maps logical window `window_idx` (16 KB slot, 0..63) to physical DRAM
 *   page `physical_page` (0..511) and commits it. Caller IF is preserved
 *   (PUSHF/CLI ... POPF); ends in near RET. Returns bytes written, or 0 if
 *   an argument is out of range.
 *
 *   Since the fragment pipeline (docs/JIT_FRAGMENTS.md) this is a thin
 *   RampageConfig-API wrapper over board.c's frag-synthesized AST role
 *   (frag/ast4.asm template): the byte sequence is unchanged and still
 *   anchored to the REMM.SYS v4.31 golden vector by test_ems_board.c.
 * ---------------------------------------------------------------------- */
size_t synthesize_map_page(uint8_t *buffer, const RampageConfig *config,
                           uint8_t window_idx, uint16_t physical_page)
{
    board_descriptor_t bd;

    if (window_idx > RAMPAGE_MAX_WINDOW || physical_page > RAMPAGE_MAX_PAGE)
        return 0;

    bd = board_ast_rampage286;           /* AST shape: 64 windows, 9-bit page */
    bd.io_base   = config->base_port;
    bd.attr_byte = config->attribute_byte;

    return bd_synthesize_map(&bd, buffer, window_idx, physical_page);
}

/* synthesize_batch_context_swap moved to jit_batch.c: the resident driver never
 * batches (one map per call), so keeping it separate stops whole-object linking
 * of jit.c from dragging it into the tier-0 EMS image. The host bench (main.c)
 * links jit_batch.c. */
