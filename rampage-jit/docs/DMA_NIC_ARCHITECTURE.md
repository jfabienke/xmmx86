# DMA-safe extended memory for ISA bus-master NICs on the 286

_Last updated: 2026-06-20 00:01 CEST_

The contract between the **XMMx86 memory manager** and a co-designed **ISA
bus-master NIC driver** for a zero-copy-ish 286 network fast path: the NIC DMAs
Ethernet frames **directly into extended-memory packet buffers** (physical
addresses < 16 MB), and the CPU reaches those buffers from real mode through
**286 LOADALL** windows — no protected-mode transitions, no conventional-memory
bounce buffers on the fast path.

The frozen ABI is in [`../dma.h`](../dma.h). This document is the rationale,
the hardware constraints, and the validation plan. **Status: contract frozen;
implementation deferred** until the extended-memory pool (sizing → EMB
allocator) exists to carve from.

---

## Premise: owning both ends buys a private, reliable ABI

The standard objection to DMA-into-XMS is that arbitrary XMS handles from
arbitrary `HIMEM` implementations give you no guarantee of physical address,
contiguity, or stability. We sidestep it entirely: **we own both the memory
manager and the NIC driver**, so we define a private contract and reserve DMA
memory **out-of-band** from the XMS allocator.

```
                 80286 real-mode DOS
        +----------------------------------+
        | XMMx86 memory manager            |
        |  - owns the extended-memory pool |
        |  - reserves DMA-safe buffers     |
        |    BEFORE publishing XMS free    |
        |  - guarantees < 16 MB, contiguous|
        |  - pinned (never compacted)      |
        |  - enforces align / boundary     |
        +----------------+-----------------+
                         | dma_xmem_buf_t (phys, len, constraints)
                         v
        +----------------------------------+
        | NIC driver (ISA bus master)      |
        |  - programs phys into descriptors|
        |  - LOADALL to inspect/build/copy |
        |  - passes xpkt_t handles upward  |
        +----------------+-----------------+
                         | ISA bus-master cycles (24-bit)
                         v
        +----------------------------------+
        | XDMABUF packet buffers < 16 MB   |
        +----------------------------------+
```

The keystone: **XDMABUF is reserved before the pool is handed to XMS** (fn
08h/88h report only the remainder), so XMS clients never see it. It is *not* an
ordinary XMS block — the manager is permitted to relocate unlocked EMBs during
compaction/realloc, which would be fatal to an in-flight DMA descriptor.
Conceptually XDMABUF is a *permanently-locked, constraint-placed EMB*: on a 286
(no paging) XMS `Lock` (0Ch) already returns linear == physical, so the only
things XDMABUF adds over a locked EMB are placement constraints (alignment,
boundary, `max_phys`) and a guarantee it is never moved.

---

## Hardware constraints (the sharp edges)

These are the things a naive design gets wrong:

1. **16-bit (AT) slot + a *true* bus master, only.** An 8-bit slot exposes 20
   address lines (1 MB). 24-bit (16 MB) addressing needs the 16-bit ISA slot
   *and* a card that drives the address bus itself. The PIO/onboard-RAM NICs
   (NE1000/NE2000/RTL8019AS) are **not** bus masters and do not apply here.
   Target chips: **AMD Lance / PCnet-ISA (Am79C960)** and the **3Com 3C515** —
   the 3C515 is the canonical ISA bus-master NIC whose DMA engine is 24-bit and
   that **famously required buffers below 16 MB** (its driver allocates exactly
   this XDMABUF class).

2. **The 64 KB-boundary rule is an 8237 artifact, not a bus-master one.** A true
   bus master increments a full 24-bit address, so the generic "must not cross
   64 KB" rule does **not** apply. `boundary` in `dma_constraints_t` is a
   *per-NIC* parameter (e.g. PCnet ring/init-block alignment), defaulting to 0
   (none) for a full 24-bit master.

3. **CLI does not stop bus-master DMA.** Masking CPU interrupts does nothing to
   bus arbitration — the NIC can win the bus *during* a CLI'd LOADALL window.
   The **ownership state machine is therefore load-bearing**, the only
   serialization between CPU and NIC access to a buffer.

4. **LOADALL's synthetic base dies on any segment reload.** `IRET` does not
   reload DS/ES, but a `pop ds` / `mov ds` (which every ISR performs) recomputes
   `base = selector << 4` and wipes the > 1 MB base LOADALL installed. So CPU
   access must be **bounded, interrupts-disabled, and must not reload the
   segment register holding the synthetic base**. And **detect CPU type first**:
   `0F 05` is the 286 LOADALL; a 386 has a different form (and would prefer
   unreal mode). The 286 fast path must refuse to fire on a 386+.

5. **A20 must be held globally enabled while DMA is live.** CPU-side LOADALL
   access to > 1 MB wraps without A20. A held global enable (XMS fn 03h, via our
   A20 manager) is a precondition of the fast path.

---

## Allocation classes

Three pools (`DMA_POOL_*` in `dma.h`):

| Pool | Where | DMA-safe | Use |
|---|---|---|---|
| `LOWDMA` | conventional < 1 MB | yes (8237) | fallback, BIOS/DOS interaction, legacy APIs |
| `XDMABUF` | extended < 16 MB | **yes (bus master)** | contiguous, pinned, NIC-visible packet buffers |
| `XMEMGEN` | extended | no | general extended store (not DMA-safe) |

`dma_alloc(const dma_constraints_t*, dma_xmem_buf_t*)` enforces, for XDMABUF:
`phys < max_phys` (≤ `DMA_ISA_MAX_PHYS`), power-of-two `alignment`, no crossing
of a non-zero `boundary` (`phys & ~(b-1) == (phys+len-1) & ~(b-1)`), physical
contiguity, and pinning for the lifetime of the allocation.

**Descriptor rings:** a full 24-bit bus master (Lance/PCnet, 3C515) can fetch
descriptors *and* buffers from the 24-bit space, so rings may also live in
XDMABUF. For a NIC whose descriptor engine is more limited, the hybrid is
rings in `LOWDMA`, buffers in `XDMABUF`.

---

## Packet-handle model

The stack consumes `xpkt_t` handles, not far pointers. The payload stays in
extended memory; the CPU touches it only through bounded LOADALL primitives.

**RX:** manager creates an RX pool → NIC driver posts buffer `phys` into the
bus-master RX ring (`DMA_OWN_RX_NIC`) → NIC DMAs a frame in → IRQ → driver marks
`DMA_OWN_RX_COMPLETE` → driver uses LOADALL only to inspect headers / checksum →
passes the `xpkt_t` up → buffer recycled to the ring.

**TX:** stack allocates an `xpkt_t` (`DMA_OWN_TX_BUILDING`) → builds the frame in
extended memory via LOADALL helpers → driver hands `phys` to the TX ring
(`DMA_OWN_TX_NIC`) → NIC DMAs it out → completion → `DMA_OWN_TX_COMPLETE` →
recycle.

The ownership states (`DMA_OWN_*`) gate who may touch a buffer; transitions are
the contract that keeps CPU LOADALL access and NIC bus-master cycles from
racing (see constraint #3).

---

## CPU-side access: bounded LOADALL primitives

No long-lived mapped-pointer abstraction is exposed — LOADALL mappings are too
fragile (constraint #4). Instead, map/copy/inspect inside a bounded primitive
and return to normal real-mode state:

```
uint16_t xmem_read16(uint32_t phys);
void     xmem_write16(uint32_t phys, uint16_t value);
void     xmem_copy_to_low(void far *dst, uint32_t src_phys, uint16_t len);
void     xmem_copy_from_low(uint32_t dst_phys, const void far *src, uint16_t len);

uint16_t xpkt_get_u16(const xpkt_t *p, uint16_t off);
void     xpkt_read(void far *dst, const xpkt_t *p, uint16_t off, uint16_t len);
void     xpkt_write(xpkt_t *p, uint16_t off, const void far *src, uint16_t len);
```

Each: `CLI` → LOADALL sets a hidden segment base = `phys & ~0xFFFF`, offset =
`phys & 0xFFFF` → bounded `rep movsw` / scalar access (≤ 64 KB per window) →
`STI`. **These share the same 286 LOADALL core as the EMB `Move` (0Bh) engine
(Phase 4)** — one primitive, two consumers.

Example (`phys 00234000h`): hidden base `00230000h`, `SI = 4000h`, then
`mov ax,[si]` reads the first payload word.

---

## Coherency posture

A baseline 286 has no CPU cache, so `dma_sync_for_device` / `dma_sync_for_cpu`
are no-ops. But some late-286/386-class boards add external cache, and there the
DMA region **must be marked non-cacheable** so the CPU does not read a stale line
the NIC overwrote. We already have this: the provider seam's
**`MM_CAP_NONCACHE` / `nc_set()`** is the mechanism — the sync hooks resolve to
`nc_set()` on cached chipsets, nothing on a bare 286. The abstraction is correct
now and future-proof for 386/486 variants.

---

## Mapping onto the existing stack

| DMA concept | Existing rampage-jit / XMMx86 piece |
|---|---|
| XDMABUF source pool | `MM_CAP_EXTENDED` provider via `mm_extended()` |
| `dma_sync_*` coherency | `MM_CAP_NONCACHE` + `nc_set()` |
| held global A20 | XMS A20 manager (`xms_a20_global_enable`, fn 03h) |
| LOADALL access core | shared with the Phase-4 EMB `Move` engine |
| pinned, contiguous, < 16 MB | reserved out-of-band, before XMS publish |
| pinning vs XMS relocation | XDMABUF ≈ permanently-locked EMB + constraints |

---

## Validation plan

The two halves must be proven **independently** — an emulator may model one
correctly and not the other:

- **CPU-side (LOADALL):** can be validated on 86Box (assuming its 286 core
  implements `0F 05` — to be confirmed). Test: synthesize a DS base into the
  XDMABUF pool, write a pattern, read it back; confirm no aliasing below 1 MB.
- **Device-side (NIC bus-master → extended memory):** **likely a gap on 86Box** —
  its NIC models appear to be NE2000-family (PIO) plus PCI cards, with no true
  ISA bus-master NIC (3C515 / PCnet-ISA). To be verified; if confirmed, the
  device half needs real hardware or a synthetic bus-master test device.

**Mandatory self-test gate** (`dma_selftest`, fast path enabled only if all
pass):

1. A20 enabled and non-wrapping.
2. LOADALL works on this CPU/emulator (and CPU is a 286, not 386+).
3. Synthetic DS/ES bases can access the XDMABUF pool.
4. NIC bus mastering can write/read the XDMABUF pool.
5. No aliasing below 1 MB.
6. Boundary/alignment constraints honored.
7. Interrupt-disabled LOADALL copy windows are bounded.

End-to-end check: allocate one RX test buffer → fill with pattern A via LOADALL
→ have the NIC (or loopback) overwrite with pattern B → read back via LOADALL →
verify B → program a TX descriptor at the buffer → confirm transmission /
loopback checksum.

---

## Open questions

- Confirm the target NIC (Lance/PCnet-ISA vs 3C515) — it fixes the real
  `alignment` / `boundary` / descriptor-placement constraints.
- Confirm 86Box's 286 LOADALL support and its ISA NIC models (drives whether
  either validation half can run in emulation).
- Whether descriptor rings go in `LOWDMA` or `XDMABUF` (NIC-dependent).
