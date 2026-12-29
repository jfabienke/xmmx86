/*============================================================================
 * dma.h - DMA-safe extended-memory allocation contract (NIC <-> MM ABI)
 *
 * The private, frozen ABI between the XMMx86 memory manager and a co-designed
 * ISA bus-master NIC driver. Because one party owns BOTH the extended-memory
 * pool and the device driver, DMA buffers are NOT ordinary XMS handles: they
 * are a distinct allocation class, reserved OUT-OF-BAND from the XMS allocator
 * (carved off before the pool is published via XMS fn 08h/88h) so they are
 * physically contiguous, pinned (never compacted/relocated), constraint-placed,
 * and ISA-visible (< 16 MB) by construction.
 *
 * The NIC sees a 24-bit physical address (programmed into a bus-master
 * descriptor). The CPU reaches the same bytes only through bounded LOADALL
 * windows (the xmem_* / xpkt_* primitives), never a long-lived mapped pointer.
 *
 * Ties: the pool is carved from an MM_CAP_EXTENDED provider (mm_provider.h);
 * coherency hooks map to MM_CAP_NONCACHE (nc_set); A20 must be held globally
 * enabled (xms_a20_global_enable) while DMA is live; the LOADALL access core is
 * shared with the EMB Move engine.
 *
 * CONTRACT ONLY -- declarations, no implementation. See DMA_NIC_ARCHITECTURE.md.
 * Targets Open Watcom C (16-bit real mode, C89); host-parseable.
 *============================================================================*/

#ifndef DMA_H
#define DMA_H

#include <stdint.h>
#include <stddef.h>

/* `__far` is a Watcom extension; neutralise it on host builds so this contract
 * header parses under clang/gcc (mirrors the cache-kit `far` shim). */
#if !defined(__WATCOMC__)
#  ifndef __far
#    define __far
#  endif
#endif

/*--- ISA addressability ----------------------------------------------------*/
#define DMA_ISA_MAX_PHYS   0x01000000UL  /* 16 MB: the 24-bit ISA bus-master ceiling.
                                          * Requires a 16-bit (AT) slot; an 8-bit
                                          * slot exposes only 20 address lines. */

/*--- allocation pools ------------------------------------------------------*/
#define DMA_POOL_LOWDMA    0   /* conventional < 1 MB: 8237/BIOS/DOS/fallback      */
#define DMA_POOL_XDMABUF   1   /* extended < 16 MB: contiguous, pinned, NIC-visible */
#define DMA_POOL_XMEMGEN   2   /* extended general store; NOT DMA-safe              */

/*--- dma_constraints_t / dma_xmem_buf_t flags ------------------------------*/
#define DMA_F_READ         0x0001u  /* device reads it (TX): MM -> NIC               */
#define DMA_F_WRITE        0x0002u  /* device writes it (RX): NIC -> MM              */
#define DMA_F_BUS_MASTER   0x0004u  /* third-party bus-master cycles (not via 8237)  */
#define DMA_F_CONTIGUOUS   0x0008u  /* must be physically contiguous (always XDMABUF)*/

/*--- direction for the coherency hooks -------------------------------------*/
#define DMA_TO_DEVICE      0
#define DMA_FROM_DEVICE    1
#define DMA_BIDIRECTIONAL  2

/*--- buffer ownership state machine ----------------------------------------
 * On a 286 this is not hygiene: CLI does NOT halt bus-master DMA, so this state
 * is the ONLY serialization between CPU (LOADALL) and NIC (bus master) access. */
#define DMA_OWN_FREE          0   /* memory manager owns it                        */
#define DMA_OWN_RX_NIC        1   /* posted to NIC RX ring; NIC may write           */
#define DMA_OWN_RX_COMPLETE   2   /* NIC wrote a frame; CPU/stack may read          */
#define DMA_OWN_TX_BUILDING   3   /* CPU/stack building payload via LOADALL          */
#define DMA_OWN_TX_NIC        4   /* handed to NIC TX ring; NIC may read            */
#define DMA_OWN_TX_COMPLETE   5   /* NIC done; manager may recycle                  */

/*============================================================================
 * Types
 *============================================================================*/

/* Constraints handed to the allocator. `boundary` is a PER-NIC quirk (a true
 * bus master drives a full 24-bit counter, so the generic 8237 64 KB rule does
 * not apply); 0 means "no boundary restriction". */
typedef struct {
    uint32_t min_phys;     /* lowest acceptable physical base (usually 0)         */
    uint32_t max_phys;     /* highest byte + 1; DMA_ISA_MAX_PHYS for ISA masters  */
    uint16_t len;          /* requested length in bytes (1 .. 65535)             */
    uint16_t alignment;    /* base alignment, power of two (2 / 4 / 16 / 256 ...) */
    uint32_t boundary;     /* must not cross this byte boundary, 0=none (64 KB =  */
                           /*   0x10000 needs 32 bits -- the classic ISA boundary)*/
    uint16_t flags;        /* DMA_F_*                                             */
    uint16_t pool;         /* DMA_POOL_*                                          */
} dma_constraints_t;

/* A satisfied allocation. `phys` is the ISA-visible physical address the NIC
 * programs into a descriptor; it is stable until dma_free(). */
typedef struct {
    uint32_t phys;         /* physical base (< max_phys, alignment honored)       */
    uint16_t len;          /* usable length in bytes                              */
    uint16_t align;        /* alignment actually applied                          */
    uint32_t boundary;     /* boundary actually honored (0 = none)                */
    uint16_t flags;        /* DMA_F_*                                             */
    uint16_t handle;       /* opaque allocator handle (for dma_free)              */
    uint16_t pool;         /* DMA_POOL_*                                          */
} dma_xmem_buf_t;

/* Packet descriptor passed UP the stack instead of a far pointer. Payload lives
 * in extended memory at `phys`; the CPU reaches it only via the bounded
 * xpkt_* / xmem_* LOADALL primitives below. */
typedef struct {
    uint32_t phys;         /* physical packet start                               */
    uint16_t len;          /* current packet length                               */
    uint16_t headroom;     /* bytes reserved before data (encapsulation)          */
    uint16_t tailroom;     /* bytes reserved after data                           */
    uint16_t pool_id;      /* owning pool                                         */
    uint16_t flags;        /* DMA_F_*                                             */
    uint16_t state;        /* DMA_OWN_* ownership                                 */
} xpkt_t;

/*============================================================================
 * ABI (declarations only -- implemented in dma_alloc.c / xmem.c later)
 *============================================================================*/

/*--- allocator: reserve XDMABUF out-of-band from the XMS pool at init -------
 * The caller reserves [base_phys, base_phys+size_bytes) BEFORE the extended
 * pool is published to XMS, then hands those bounds here. */
int           dma_pool_init(unsigned long base_phys, unsigned long size_bytes); /* 0 = ok */
unsigned long dma_pool_free(void);                         /* total free bytes in the pool */
int           dma_alloc(const dma_constraints_t *c, dma_xmem_buf_t *out);  /* 0 = ok, -1 = no fit */
int           dma_free(const dma_xmem_buf_t *buf);         /* 0 = ok, -1 = unknown handle */

/*--- CPU-side coherency hooks (no-op when NC-marked or <486; WBINVD on 486+) -*/
void dma_set_nc_active(int active);
void dma_sync_for_device(const dma_xmem_buf_t *buf, int direction);
void dma_sync_for_cpu(const dma_xmem_buf_t *buf, int direction);

/*--- XDMABUF reserve hardening (dma_nc.c) ----------------------------------
 * Wired beside dma_pool_init in xms_core.c; see dma_nc.c. Both best-effort.
 *   dma_mark_noncacheable: program the SCAMP NC window over [base_kb,+size_kb).
 *     Returns 1 if marked, 0 if not a SCAMP machine / bad params.
 *   dma_span_is_dram: write/read-back confirm a span is real DRAM (Layer 2 of
 *     the 15-16 MB hole guard). 1 = DRAM, 0 = open-bus hole. 386+ only (caller
 *     gates: 286 xmem is LOADALL, which hangs on 86Box). */
unsigned int dma_mark_noncacheable(unsigned long base_kb, unsigned long size_kb);
int          dma_span_is_dram(unsigned long base_phys, unsigned long len);
int          dma_readback_ok(const unsigned int *wrote, const unsigned int *got, int n);
#if !defined(__WATCOMC__)
/* host-only sim for the NC register file (test_dma_nc.c) */
void          dma_nc_sim_reset(void);
void          dma_nc_sim_scamp(unsigned char sig);   /* SCAMP (no NC reg; 0x0E is ABAXS) */
void          dma_nc_sim_scat(void);                 /* SCAT 0x22/0x23 (0x1C boundary)   */
void          dma_nc_sim_forex(void);                /* Forex 0x22/0x23 (0x15 boundary)  */
unsigned char dma_nc_sim_reg(unsigned char reg);
#endif

/*--- LOADALL access primitives: bounded, CLI'd, never a live mapping --------
 * Backed by the same 286 LOADALL core as the EMB Move engine. */
uint16_t xmem_read16(uint32_t phys);
void     xmem_write16(uint32_t phys, uint16_t value);
void     xmem_copy_to_low(void __far *dst, uint32_t src_phys, uint16_t len);
void     xmem_copy_from_low(uint32_t dst_phys, const void __far *src, uint16_t len);

/*--- packet accessors (LOADALL internally; callable from real mode) ---------*/
uint16_t xpkt_get_u16(const xpkt_t *p, uint16_t off);
void     xpkt_read(void __far *dst, const xpkt_t *p, uint16_t off, uint16_t len);
void     xpkt_write(xpkt_t *p, uint16_t off, const void __far *src, uint16_t len);

/*--- fast-path gate: prove A20 / LOADALL / NIC-DMA before trusting any of it -
 * dma_selftest() proves the MM/CPU side (pool reserved, A20 held, LOADALL round-
 * trip to extended DMA memory, constraint placement); it returns DMA_ST_OK or the
 * first failing DMA_ST_* code. Gate #4 (a specific NIC's bus master can reach the
 * pool) is NOT covered -- that needs the device and is the NIC driver's own probe
 * (analogous to the 8237 dma_probe for UMBs); both are real-hardware-gated. */
#define DMA_ST_OK           0
#define DMA_ST_NO_POOL    (-1)   /* no XDMABUF reserved (dma_pool_init not run)    */
#define DMA_ST_A20        (-2)   /* A20 not held -> LOADALL to >1 MB would wrap    */
#define DMA_ST_ROUNDTRIP  (-3)   /* LOADALL write/read-back to the pool failed     */
#define DMA_ST_CONSTRAINT (-4)   /* alignment / boundary placement not honored     */
int      dma_selftest(void);                               /* 0 = fast path safe */

#endif /* DMA_H */
