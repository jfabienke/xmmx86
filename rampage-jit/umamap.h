/*============================================================================
 * umamap.h - Upper Memory Area scanner / classifier (Manifest-inspired)
 *
 * Classifies each 16 KB block of 0xA0000-0xFFFFF so the action layer knows
 * which blocks are SAFE to hand to mm_claim_umb(). Detection pipeline:
 *   - A0000-BFFFF reserved as video (conservative; VIDRAM reclaim is opt-in)
 *   - F0000-FFFFF = system BIOS
 *   - C0000-EFFFF: option-ROM 55AA scan, then non-destructive write/read-back
 *   - user X= excludes override everything
 *
 * Conservative by default (the EMM386 "HIGHSCAN off" posture): only blocks
 * proven EMPTY (no ROM, not writable, open-bus 0xFF) become UMB candidates.
 * Writable-but-unowned RAM and non-FF non-ROM regions are left alone.
 *
 * Memory/probe access is abstracted (uma_io.c) so the classifier is testable
 * on a host against a simulated UMA.
 *============================================================================*/

#ifndef UMAMAP_H
#define UMAMAP_H

typedef enum {
    UMA_UNKNOWN = 0,
    UMA_EMPTY,        /* open bus / unpopulated  -> UMB candidate          */
    UMA_RAM,          /* writable RAM (adapter/shadow/ours) -> occupied    */
    UMA_OPTION_ROM,   /* 55AA option/video ROM, or ROM-like (non-FF)       */
    UMA_SYSTEM_ROM,   /* F0000-FFFFF system BIOS                            */
    UMA_VIDEO,        /* A0000-BFFFF video buffer                          */
    UMA_EXCLUDED      /* user X= / policy reserved                         */
} uma_class_t;

#define UMA_FIRST_SEG    0xA000u   /* scan base (0xA0000)            */
#define UMA_BLOCK_PARA   0x400u    /* 16 KB in paragraphs           */
#define UMA_BLOCKS       24        /* (0x100000-0xA0000)/16K = 24   */

typedef struct {
    uma_class_t cls[UMA_BLOCKS];
} uma_map_t;

/* Classify the UMA. `excludes` is an array of segments to force-exclude
 * (CONFIG.SYS X=), `n_excludes` its length (0/NULL for none). */
void uma_scan(uma_map_t *m, const unsigned int *excludes, int n_excludes);

/* Fill `out` with the segments of UMB-candidate (EMPTY) blocks, capped at
 * `max`; returns the number written. */
int  uma_umb_candidates(const uma_map_t *m, unsigned int *out, int max);

unsigned int uma_block_seg(int idx);        /* block index -> segment       */
const char  *uma_class_name(uma_class_t c); /* short label for reports      */

/*--- probe primitives (uma_io.c): DOS = far ptr + BIOS; host = simulated ---*/
unsigned char uma_read(unsigned int seg, unsigned int off);
int           uma_probe_writable(unsigned int seg);   /* 1 = writable RAM block */

#ifdef DMA_GATE
/* Thorough DESTRUCTIVE 16K test (UMB_DRVR 0x1036): address-pattern fill + full
 * read-back -> rejects aliased / partially-decoded shadow a single-word probe
 * accepts. Empty candidate blocks only. 1 = fully writable + uniquely decoded. */
int uma_verify_block(unsigned int seg);
#endif

#if !defined(__WATCOMC__)
/*--- host UMA simulation hooks ---*/
void umasim_reset(void);                                   /* all blocks empty (0xFF) */
void umasim_set_ram(unsigned int seg, int blocks);         /* writable RAM            */
void umasim_set_rom(unsigned int seg, unsigned int kb);    /* valid 55AA ROM image    */
#ifdef DMA_GATE
void umasim_set_verify_fail(unsigned int seg);             /* aliased/partial/RO shadow */
#endif
#endif

#endif /* UMAMAP_H */
