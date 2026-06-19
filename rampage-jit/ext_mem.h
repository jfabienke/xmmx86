/*============================================================================
 * ext_mem.h - Extended-memory sizing + the MM_PROV_EXTENDED provider
 *
 * Sizes contiguous RAM above 1 MB (INT 15h AH=88h, with a CMOS 17h/18h
 * fallback) and publishes it through mm_extended() as the linear extended-
 * memory pool the XMS EMB allocator -- and the out-of-band DMA reservation
 * (dma.h) -- carve from. On a 286 the ceiling is 15 MB (16 MB - the first MB).
 *
 * Host-buildable: the BIOS/CMOS reads are Watcom-only; the host build returns a
 * settable simulated size (ext_sim_set_kb) for the conformance harness.
 *============================================================================*/

#ifndef EXT_MEM_H
#define EXT_MEM_H

#include "mm_provider.h"

/* Contiguous extended memory above 1 MB, in KB. 0 if none / unsupported.
 * DOS: INT 15h AH=88h, falling back to CMOS registers 0x17 (lo) / 0x18 (hi). */
unsigned long ext_mem_size_kb(void);

/* Base of extended memory: always 1024 KB (the 1 MB line). */
unsigned long ext_mem_base_kb(void);

/* Size extended memory and, if any is present, build an MM_PROV_EXTENDED
 * provider over it. Returns MM_OK, or MM_UNSUP if there is no extended memory. */
int mm_extended_autodetect(mm_provider_t *out);

/* First registered provider advertising MM_CAP_EXTENDED, or NULL. The EMB
 * allocator uses this to find its backing pool (extended memory is not in the
 * real-mode UMA, so it is found by capability, not by mm_find()'s segment). */
mm_provider_t *mm_find_extended(void);

#if !defined(__WATCOMC__)
/* Host-only: set the simulated extended-memory size (KB) for tests. */
void ext_sim_set_kb(unsigned long kb);
#endif

#endif /* EXT_MEM_H */
