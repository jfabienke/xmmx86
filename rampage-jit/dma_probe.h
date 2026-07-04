/*============================================================================
 * dma_probe.h - INIT-time DMA-reachability gate for UMB block acceptance
 *
 * A shadow-RAM UMB that the CPU can read/write but that the ISA DMA controller
 * cannot reach is a trap: a disk/floppy/network buffer placed there has its DMA
 * transfer silently go to the bus instead of the shadow RAM -> corruption. The
 * reference driver UMB_DRVR 5.22 guards this (its channel-3 DMA probe @0x7B6),
 * and our CPU-only write/read-back VERIFY does not. This probe closes that gap:
 * it runs a real 8237 memory-to-memory DMA cycle that writes a signature INTO a
 * candidate 16K block and checks the CPU reads it back -- i.e. DMA actually
 * reached the block.
 *
 * Self-calibrating: dma_probe_calibrate() runs the identical test against a
 * known-good conventional-RAM control buffer first. If that fails (the chipset
 * lacks 8237 mem-to-mem, or the machinery is otherwise untrusted) the gate is
 * DISABLED and dma_block_reachable() returns 1 for every block -- fail-OPEN to
 * the existing CPU-only verify, never worse than before. INIT-only; the caller
 * owns two >=16-byte scratch buffers (source + control) and passes their
 * physical addresses.
 *============================================================================*/

#ifndef DMA_PROBE_H
#define DMA_PROBE_H

/* Register the caller's two scratch buffers (each >= 16 bytes, not crossing a
 * 64 KB physical boundary): src = DMA source, ctl = conventional-RAM positive
 * control destination. Must be called before calibrate/reachable. */
void dma_probe_init(unsigned long src_phys, unsigned long ctl_phys);

/* Positive control: DMA into the ctl buffer. Returns 1 if the DMA test is
 * trustworthy on this machine (gate active), 0 if not (gate fail-open). */
int  dma_probe_calibrate(void);

/* 1 if an 8237 DMA cycle can write the 16K UMB block at paragraph `seg`
 * (e.g. 0xD000), 0 if not. Auto-calibrates on first call. When the gate is
 * fail-open (calibration failed) this always returns 1. */
int  dma_block_reachable(unsigned int seg);

#if !defined(__WATCOMC__)
/*--- host 8237 simulation hooks (test only) ---*/
void dma_sim_reset(void);
void dma_sim_set_mem2mem(int supported);                 /* 0 => no mem-to-mem */
void dma_sim_set_unreachable(unsigned int seg_lo, unsigned int seg_hi); /* [lo,hi) DMA-dark */
#endif

#endif /* DMA_PROBE_H */
