/* ========================================================================
 * rampage.h - Hardware abstraction + JIT linkage for the AST RAMpage! 286
 *
 * Bare-metal real-mode memory manager that drives the RAMpage 286 mapping
 * ASIC directly, bypassing REMM.SYS / REX.SYS and the LIM/EMS 4.0 software
 * layer. The register encodings here were lifted from REMM.SYS v4.31 by
 * disassembly (radare2) and cross-checked against the Rampage 286 manual.
 * See docs/HARDWARE_INTERFACE.md and ../remm-analysis/v431/.
 *
 * Target compiler: Open Watcom C (wcc, 16-bit real mode, -ms/-mc).
 * Host-buildable for the JIT byte-verification harness (clang/gcc): the
 * Watcom-specific #pragma aux blocks are guarded by __WATCOMC__.
 * ======================================================================== */

#ifndef RAMPAGE_H
#define RAMPAGE_H

#include <stdint.h>
#include <stddef.h>

/* ------------------------------------------------------------------ *
 *  Hardware constants (confirmed: REMM.SYS v4.31 + Rampage 286 manual)
 * ------------------------------------------------------------------ */

/* A single configured base makes the ASIC decode 8 I/O ports; the high
 * address nibble selects the register bank (manual A.2 / binary OR dx,bank). */
#define RAMPAGE_BANK_PAGE     0x0000u  /* BASE        : page (DRAM bank) register */
#define RAMPAGE_BANK_ENABLE   0x4000u  /* BASE|0x4000 : global map enable / commit */
#define RAMPAGE_BANK_CONTROL  0x8000u  /* BASE|0x8000 : control / reset / unmap   */
#define RAMPAGE_BANK_MAP      0xC000u  /* BASE|0xC000 : mapping (window-select)    */
#define RAMPAGE_COMMIT_OFF    0x0001u  /* BASE|0x4001 : commit register offset     */

/* Valid DIP-switch base ports (manual Table 2-3 / REMM probe table @0x2E01). */
#define RAMPAGE_BASE_0208     0x0208u
#define RAMPAGE_BASE_0218     0x0218u  /* factory default */
#define RAMPAGE_BASE_0258     0x0258u
#define RAMPAGE_BASE_0268     0x0268u
#define RAMPAGE_BASE_02A8     0x02A8u
#define RAMPAGE_BASE_02B8     0x02B8u
#define RAMPAGE_BASE_02E8     0x02E8u

#define RAMPAGE_MAX_WINDOW    63u      /* 64 logical 16 KB windows (0..63), <1 MB */
#define RAMPAGE_MAX_PAGE      511u     /* physical DRAM page is 9-bit (8 MB)       */
#define RAMPAGE_WINDOW_KB     16u      /* each window / DRAM page is 16 KB         */

/* Encoding formulae (verified, branchless immediates).
 *   window_idx = linear_address / 16KB    e.g. 0xD0000 -> 52
 *   BASE|0xC000  <- window_idx << 2       (= seg_hi, e.g. 0xD0 for window 52)
 *   BASE (16-bit)<- (P << 2) | 2          P = physical DRAM page; bit1 = active */
#define RAMPAGE_WIN_SELECT(win)   ((uint8_t)((win) << 2))
#define RAMPAGE_PAGE_REG(p)       ((uint16_t)((((p) & 0x01FFu) << 2) | 2u))
#define RAMPAGE_STATUS_ACTIVE     0x02u   /* IN AL,BASE bit 1 = window mapped/active
                                           * (newer type-0x20 boards; older = 0x80) */

/* ------------------------------------------------------------------ *
 *  Driver configuration
 * ------------------------------------------------------------------ */

typedef struct {
    uint16_t base_port;       /* DIP-switch base, e.g. RAMPAGE_BASE_0218 */
    uint8_t  attribute_byte;  /* mapping attribute written to BASE|0xC001 */
} RampageConfig;

/* ------------------------------------------------------------------ *
 *  JIT code-generation engine (jit.c) - portable C
 *
 *  Each emitter writes a self-contained real-mode primitive into `buffer`
 *  and returns the byte count (0 on out-of-range input). Emitted blocks
 *  preserve the caller's interrupt flag (PUSHF/CLI ... POPF) and end with a
 *  near RET, so they must be invoked by a NEAR CALL from the same code
 *  segment (see docs for the far-call / relocation note).
 * ------------------------------------------------------------------ */

size_t synthesize_map_page(uint8_t *buffer, const RampageConfig *config,
                           uint8_t window_idx, uint16_t physical_page);

size_t synthesize_batch_context_swap(uint8_t *buffer, const RampageConfig *config,
                                     size_t window_count);

/* ------------------------------------------------------------------ *
 *  Hardware primitives (driver.asm) - NASM, Watcom register convention
 *
 *  The #pragma aux blocks pin the leading-underscore symbol names AND the
 *  argument registers so the C side matches the hand-written NASM. They are
 *  inert on non-Watcom hosts (the harness only calls these under
 *  RUN_ON_HARDWARE).
 * ------------------------------------------------------------------ */

/* Returns 1 if window is mapped/active (status bit set), else 0. */
extern int  verify_uma_target_active(unsigned window_idx, unsigned base_port,
                                     unsigned attr);
/* Clears all mappings on the board at base_port. */
extern void execute_nasm_unmap(unsigned base_port);

#if defined(__WATCOMC__)
#pragma aux verify_uma_target_active "_*"   \
        parm  [ax] [dx] [bx]                \
        value [ax]                          \
        modify [ax dx];

#pragma aux execute_nasm_unmap "_*"         \
        parm  [dx]                          \
        modify [ax dx];
#endif

#endif /* RAMPAGE_H */
