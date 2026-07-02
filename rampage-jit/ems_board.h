/*============================================================================
 * ems_board.h - bind the EMS manager backend to the board JIT
 *
 * The EMS handle/page manager (ems_core.c) decides WHICH board page belongs in
 * WHICH of the four page-frame windows; this backend makes it so by driving the
 * descriptor-driven board JIT (board.c / jit.c) -- the same byte-verified
 * bank-switch emitters the XMS board provider uses. "LIM EMS 3.2 over the board
 * JIT": ems_board_map() emits one board-specific map primitive per call and
 * (on target) executes it. Tier-0 only -- see docs/EMS_DESIGN.md.
 *============================================================================*/

#ifndef EMS_BOARD_H
#define EMS_BOARD_H

#include "board.h"   /* board_descriptor_t */

/* Bind the EMS backend to a specific board. frame_seg is the chosen 64 KB EMS
 * page-frame segment (the four physical windows start there); total_pages is the
 * board's installed 16 KB page count, capped to the board's max page and to
 * EMS_MAX_PAGES. Registers ems_board_map() via ems_backend_set() so the manager
 * drives the JIT. */
void ems_board_install(const board_descriptor_t *bd, unsigned int frame_seg,
                       unsigned int total_pages);

/* INIT-time provisioning (ems_provider.c): validate a recognized board + a
 * reserved UMA page-frame, seed the manager, and report whether EMS came up.
 * Returns 1 if provisioned (INT 67h should be hooked + EMMXXXX0 chained). */
int          ems_provider_init(const board_descriptor_t *bd, unsigned int frame_seg,
                               unsigned int total_pages);
/* INIT one-shot: recognize a slot-eligible board for `tier` (bd_detect) and seed
 * the provider over it. Returns 1 if EMS came up, 0 if no board / seed failed. */
int          ems_autostart(int tier);
/* INIT detect-probe: recognize a board and auto-pick the EMS API level from its
 * capacity (sets g_ems_level). arg packs AL = tier, AH = level cap (0x32 =
 * the /EMS32 lean force, 0 = automatic). Returns 0x40 / 0x32 / 0 (none). */
int          ems_detect_level(int arg);
/* /EMSHIGH one-page pin: detect, pin the board's top page into frame window 3
 * as writable UMA for the stub's load-high claim, exclude it from the EMS pool,
 * drop the client-mappable window count to 3. arg as ems_detect_level. Returns
 * the claim segment (frame+0C00h) or 0 (no board / JIT-only family / too small). */
unsigned int ems_uma_pin(int arg);
int          ems_provider_active(void);
unsigned int ems_provider_frame(void);

#if !defined(__WATCOMC__)
/* Host conformance hook: the last bank-switch primitive the backend emitted
 * (so a test can byte-compare it against bd_synthesize_map's golden output). */
const unsigned char *ems_board_last(unsigned int *len);
#endif

#endif /* EMS_BOARD_H */
