/*============================================================================
 * gxfer.h - g_xfer: the CPU-dispatched extended-memory transfer substrate
 *
 * One boring, testable abstraction beneath every mover in the project: the EMB
 * Move (0Bh), the DMA packet primitives, and (later) the self-relocation copy.
 * g_xfer_init() detects the CPU once and selects a backend; the copy calls then
 * route to it. This is the JIT-the-exact-primitive thesis at the mover level.
 *
 *   8086/8088  -> segmented real-mode copy (conventional only; no >1 MB path)
 *   80286      -> 286 LOADALL (hidden descriptor base >1 MB)
 *   80386+     -> unreal-mode rep movsd (flat 4 GB-limit segment, 32-bit offs)
 *
 * Contract: copies arbitrary byte counts; >64 KB single transfers need a 386+
 * backend (GXFER_F_OVER64K); reaching >1 MB needs GXFER_F_OVER1MB; forward
 * semantics only (no overlap promise unless a caller adds one); never leaves the
 * CPU in a protected/unreal transitional state after return.
 *
 * Host-buildable: the linear core runs over a model memory array so the verifier
 * exercises every length/boundary case off-target; the 386/286 execution asm is
 * validated on 86Box.
 *============================================================================*/

#ifndef GXFER_H
#define GXFER_H

#include <stdint.h>

#if !defined(__WATCOMC__)
#  ifndef __far
#    define __far
#  endif
#endif

typedef enum {
    GXFER_CPU_8086     = 0,
    GXFER_CPU_286      = 2,
    GXFER_CPU_386_PLUS = 3
} gxfer_cpu_t;

/* caps.flags */
#define GXFER_F_OVER1MB  0x0001u   /* backend can reach extended memory (>1 MB) */
#define GXFER_F_OVER64K  0x0002u   /* backend handles a single >64 KB transfer  */

typedef struct {
    gxfer_cpu_t cpu;
    unsigned    flags;
    const char *name;              /* "segmented" / "loadall" / "unreal" */
} gxfer_caps_t;

/* a linear transfer descriptor (passed to the asm backends) */
typedef struct {
    uint32_t dst;                  /* destination linear address */
    uint32_t src;                  /* source linear address      */
    uint32_t len;                  /* byte count                 */
} gxfer_op_t;

/* Detect the CPU, pick the backend, fill caps. Returns 0 on success. */
int g_xfer_init(gxfer_caps_t *caps);

/* Enable the CPU-native fast mover (286 LOADALL / 386 unreal). Default OFF until
 * the self-test (#64) proves it on this machine; if it can't be proven, EMB MOVE
 * returns an error (there is no BIOS fallback). */
void g_xfer_set_fast(int on);

/* Is the CPU-native fast mover currently selected? (reflects the self-test.) */
int g_xfer_fast(void);

/* Prove the CPU-native fast mover on THIS machine: round-trip a known pattern
 * through scratch_lin (a >1 MB linear address that is free to clobber) and
 * compare byte-for-byte. Enables the fast path (g_fast) iff it verifies;
 * otherwise the fast path stays off and EMB MOVE returns an error. The caller
 * must guarantee A20 is enabled. Returns 1 if the fast path is now on, else 0
 * (including 8086, which has no >1 MB mover). */
int g_xfer_self_test(uint32_t scratch_lin);

/* Linear-address core (0..16 MB on a 286, 0..4 GB on a 386): the substrate the
 * EMB Move and DMA primitives sit on. Returns 0 on success, -1 on a constraint
 * the selected backend can't meet (e.g. >1 MB on an 8086). */
int g_xfer_copy_lin(uint32_t dst_lin, uint32_t src_lin, uint32_t len);

/* Far-pointer convenience (conventional / HMA): seg:off -> linear, then core. */
int g_xfer_copy_far(void __far *dst, const void __far *src, uint32_t len);

/* 386 unreal-mode GDT builder (host byte-verifiable): null descriptor at [0..7]
 * + one flat 4 GB-limit (G=1) ring-0 data descriptor at [8..15]. */
void gxfer_build_flat_gdt(unsigned char *gdt);

#if !defined(__WATCOMC__)
/* host verifier hooks: force the CPU tier and reach the model memory */
void           gxfer_test_force_cpu(gxfer_cpu_t cpu);
unsigned char *gxfer_test_mem(void);
uint32_t       gxfer_test_mem_size(void);
#endif

#endif /* GXFER_H */
