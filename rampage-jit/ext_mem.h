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
 * DOS: uses DEVICE= INIT capture (via ext_mem_set_boot_kb) when available,
 * else INT 15h AH=88h with CMOS 0x17/0x18 fallback only when CF=1. */
unsigned long ext_mem_size_kb(void);

/* Record boot-time INT 15h AH=88h KB (captured in xmmx86.asm before hooking
 * INT 15h and with any CHIP REMP384 teardown KB deducted). */
void ext_mem_set_boot_kb(unsigned int kb, int valid);

/* Base of extended memory: always 1024 KB (the 1 MB line). */
unsigned long ext_mem_base_kb(void);

/* Raw physical CMOS extended memory (KB) so linear-board probing never collides
 * with top-down motherboard RAM reserved by a prior INT 15h/88h consumer (N2). */
unsigned long ext_mem_cmos_kb(void);

#ifdef DMA_NIC
/* Clamp a reported extended size (KB) down to a HOLE-HONORING extent, so the
 * <16 MB pool -- and the XDMABUF carve at its top -- never spans a 15-16 MB
 * memory hole / ISA aperture. ext_mem_size_kb() uses INT 15h/88h (which stops at
 * the first hole) but falls back to raw CMOS, which honors no holes; this caps
 * that against INT 15h/E801 (the 1-16 MB extent, split precisely at the hole) and
 * 88h. Never RAISES the size. Compiled only under DMANIC (Layer 1 XDMABUF guard). */
unsigned long ext_hole_honoring_kb(unsigned long reported_kb);
#endif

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
#ifdef DMA_NIC
/* Host-only: inject the E801 / 88h hole-honoring oracles (0 = oracle absent). */
void ext_sim_set_oracles(unsigned long e801_kb, unsigned long h88_kb);
#endif
#endif

#endif /* EXT_MEM_H */
