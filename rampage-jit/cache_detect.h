/*============================================================================
 * cache_detect.h - probe for an extended-configurable ISA RAM board
 *
 * RAM-board caching (ISA_BOARD_MEMORY.md §6): find the contiguous linear RAM a
 * board adds ABOVE the motherboard's extended-memory top, so the manager can
 * register it as a slower XMS extent. This is the substantial, board-specific
 * caching logic; it lives in the SEPARATE, board-conditional caching blob (never
 * linked into the resident XMS engine), so a board-less machine carries none of
 * it. Host-testable: the memory seam below is the CPU-dispatched >1 MB mover on
 * the target and an injectable bounded model in tests.
 *============================================================================*/
#ifndef CACHE_DETECT_H
#define CACHE_DETECT_H

#include "cache_abi.h"          /* SPEED_* classes (shared host + target)        */

/* Probe granularity: a 64 KB block (a multiple of the 16 KB EMS page). */
#define CACHE_STEP_KB  64UL

/* Minimum fast-extent slope (PIT counts) below which the timer cannot resolve
 * per-byte cost, so the calibration declines to classify (SPEED_UNKNOWN) rather
 * than dividing by noise. Any real <=~50 MHz machine moving the 64 KB big sample
 * spends thousands of counts; only a too-fast host (e.g. a TCG emulator, where
 * the copy is sub-microsecond) falls below this -- there UNKNOWN is the honest
 * answer. See cache_init.c (cache_calibrate) and ISA_BOARD_MEMORY.md §12. */
#define CACHE_SLOPE_MIN  16

/* Contiguous installed KB of board RAM at/above base_kb, walking up to max_kb in
 * CACHE_STEP_KB blocks: each block round-trips a block-keyed signature AND
 * re-checks the base anchor (a write that wraps onto the anchor reveals a
 * size-aliasing board). Returns 0 if no RAM answers at base_kb. Non-destructive
 * intent: probes only at/above base_kb (never the motherboard RAM the manager
 * will hand out); the caller bounds base_kb with the detected motherboard top
 * and may narrow it with a /BOARD= hint. INIT-only. Mirrors the EMS provider's
 * bd_count_pages discipline, applied to linear memory. */
unsigned long cache_probe_extent(unsigned long base_kb, unsigned long max_kb);

/* Memory seam: linear (>=1 MB) 16-bit access. Target impl wraps the
 * CPU-dispatched mover (xmem_*); host tests inject a bounded board model. */
unsigned int  cache_mem_read16(unsigned long phys);
void          cache_mem_write16(unsigned long phys, unsigned int val);

/* Advisory speed classification from the two-size latency samples (PIT counts
 * for the small/big copy over the fast pool and the board extent). Pure
 * arithmetic, host-tested: subtracting the small from the big sample cancels the
 * fixed per-call mover overhead, leaving each extent's per-byte slope, and the
 * board/fast slope ratio (x256) decides the SPEED_* class. Returns SPEED_UNKNOWN
 * if the fast slope is below CACHE_SLOPE_MIN (timer too coarse). *ratio_x256 (if
 * non-null) receives the measured ratio, 0 when UNKNOWN. */
unsigned char cache_classify(unsigned int tf_small, unsigned int tf_big,
                             unsigned int tb_small, unsigned int tb_big,
                             unsigned int *ratio_x256);

#endif /* CACHE_DETECT_H */
