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

/* Probe granularity: a 64 KB block (a multiple of the 16 KB EMS page). */
#define CACHE_STEP_KB  64UL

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

#endif /* CACHE_DETECT_H */
