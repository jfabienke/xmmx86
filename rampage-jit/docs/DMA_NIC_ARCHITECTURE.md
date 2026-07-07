# DMA-safe extended memory for ISA bus-master NICs on the 286

_Last updated: 2026-07-05 08:20 CEST_

The contract between the **XMMx86 memory manager** and a co-designed **ISA
bus-master NIC driver** for a zero-copy-ish 286 network fast path: the NIC DMAs
Ethernet frames **directly into extended-memory packet buffers** (physical
addresses < 16 MB), and the CPU reaches those buffers from real mode through
**286 LOADALL** windows — no protected-mode transitions, no conventional-memory
bounce buffers on the fast path.

The frozen ABI is in [`../dma.h`](../dma.h). This document is the rationale,
the hardware constraints, and the validation plan.

## Status (2026-07-04): manager side implemented + host-green; NIC side + device-validation pending

The extended-memory pool the earlier "deferred" note waited on now exists (Phase 4),
so the **memory-manager half of the contract is built and host-tested**:

| Piece | State |
|---|---|
| `dma.h` frozen ABI + `DMA_ST_*` selftest codes | ✅ |
| `dma_alloc.c` — `dma_pool_init` / `dma_alloc` / `dma_free` / constraint enforcement / `dma_sync_*` | ✅ **19 host checks** |
| `xmem.c` — `xmem_*` / `xpkt_*` LOADALL primitives over the shared Phase-4 `g_xfer` mover | ✅ **5 host checks** |
| `dma_selftest.c` — MM/CPU-side fast-path gate (pool / A20 / LOADALL round-trip / constraints) | ✅ **4 host checks** |
| **XDMABUF out-of-band reservation wired into INIT** (`xms_core.c`, before `xms_emb_init`) | ✅ **opt-in `DMANIC=1`** |

The reservation carves `DMA_NIC_RESERVE_KB` (default 128) off the **top** of the
extended pool before publishing XMS free, then hands the remainder to the EMB pool
— exactly the keystone below. It is **build-gated (`DMANIC=1`, off by default)** so
the shipping resident stays byte-identical (21400 B); a `DMANIC=1` build links the
DMA objects into tiers 1/2 (≈26 KB `.SYS`). `dma_selftest` is **not** auto-run at
INIT (LOADALL during CONFIG.SYS hangs the boot context — same reason the Move
self-test is deferred to first use); the NIC fast path calls it at runtime.

**Device-side memory contract PROVEN on 86Box** (2026-07-04, `flopdma.c`): a real device
(floppy, 8237 ch2, page register) DMAs a sector to physical `0x100000` and the CPU reads it
back, full `memcmp` MATCH — so DMA lands at ≥1 MB and the "device writes extended, CPU reads
it" contract holds (details in the Validation section). `dma_selftest` still deliberately does
not claim gate #4 in-driver; this is the standalone e2e proof of the concern it defers.

**⚠ CPU-side read path — 86Box 286 emulator wall (2026-07-05, `loadtest.c`):** the CPU reaches the
XDMABUF via **286 LOADALL** windows, and LOADALL **reads** (extended→conventional, `DS.base ≥ 1 MB`)
**hang the 286 in 86Box** — reproduced identically on a SCAT `deskmaster286` *and* a plain-AT `ibmat`.
LOADALL **writes** (conv→extended, `ES.base ≥ 1 MB`) work fine and repeatedly (oracle-confirmed). Source
cause: `opLOADALL` (`x86_ops_misc.h:891`) tracks a `CPU_STATUS_NOTFLATDS`/`NOTFLATSS` slow-path flag but
has **no `NOTFLATES`**, so an extended **DS** (read source) and an extended **ES** (write target) take
different core paths — only the DS-read path hangs. Real 286 hardware supports extended-DS reads (the
documented LOADALL "unreal-mode" technique HIMEM-class movers used), so this is an **emulator limitation,
not a defect in `loadall.asm`**. **Consequence:** the tier-1 (286) `xmem_*`/`xpkt_*` **read** primitives —
and any 286 XMS-Move *fetch* — are **host-green but cannot be validated on 86Box** and currently hang there;
the 386+ unreal mover is unaffected. The **write** half of the fast path (device→extended→…) is solid on
both 86Box and (by inference) hardware. Real-286 hardware (or an 86Box `opLOADALL` fix) is the gate for the
286 read path.

**QEMU cross-check (2026-07-05, `movtest.c`):** the read hang is **specific to 86Box's 286 LOADALL** — it does
*not* reproduce on the 386+ read path. QEMU (no 286 model; 486 floor → the driver's **unreal** mover) runs the
extended read cleanly: `g_xfer_self_test` (conv→ext→conv round-trip incl. the ext read-back) **PASSes**, an
explicit `0x100000` read matches its `FFFF:` sentinel, and a `0x400000` round-trip is OK — no hang, correct
data. QEMU can't exercise 286 LOADALL by construction, so the two are orthogonal: **tier-2 (386+) reads are
proven on both emulators; only tier-1 (286 LOADALL) reads are broken, and only on 86Box.**

**Still open:** (a) the co-designed **NIC driver** (3C515 / PCnet-ISA) is unwritten; (b) a
**true card-arbitrated bus master** (not the 8237 path) — with constraint #3's CLI-can't-stop-it
hazard — still needs real hardware, since 86Box has no ISA bus-master NIC (NE2000 = PIO); (c) the
286 LOADALL **read** path above.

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
- **Device-side (DMA → extended memory): the memory contract is now PROVEN on 86Box**
  (2026-07-04, `flopdma.c`). A real device — the **floppy, 8237 ch2, 24-bit via the
  page register** — DMAs a sector to physical `0x100000` and the CPU reads it back
  (sentinel `C3` → sector data; full 512-byte `memcmp` vs an INT 13h golden MATCHes;
  `0x55AA` present). So 86Box **honors the page register and lands device DMA at ≥1 MB**,
  and the "device writes extended memory, CPU reads it via a bounded window" contract
  holds. This is the crack the software-requested 8237 probe could not open (86Box models
  DMA device-driven — a device must pull the cycle). **Caveat:** this proves the
  *8237-driven* path (page register), not a *true card-arbitrated bus master* (constraint
  #3's CLI-can't-stop-it hazard) — 86Box still has no ISA bus-master NIC (NE2000 = PIO), so
  the true-bus-master half remains real-hardware-gated. The mechanism generalizes to any
  `<16 MB` page (the 8237 doesn't care about the address); only the CPU-side read-back is
  address-dependent — `flopdma` used a real-mode `FFFF:` window for the HMA, higher buffers
  need LOADALL/unreal. (Aside: standalone 286 LOADALL and this BIOS's INT 15h AH=87h both
  failed as read-back paths on the deskmaster — worth a separate look, but orthogonal to the
  DMA result, which the HMA read-back settled.)

**Mandatory self-test gate** (`dma_selftest`, fast path enabled only if all
pass). Implementation status (`dma_selftest.c`, host-tested):

1. A20 enabled and non-wrapping. — ✅ `DMA_ST_A20` (via `xms_a20_query`).
2. LOADALL works on this CPU/emulator (and CPU is a 286, not 386+). — ✅ covered by the
   pool round-trip (rides `g_xfer`, which selects LOADALL vs unreal by CPU).
3. Synthetic DS/ES bases can access the XDMABUF pool. — ✅ `DMA_ST_ROUNDTRIP`.
4. NIC bus mastering can write/read the XDMABUF pool. — ⛔ **not covered by `dma_selftest`**
   (needs the device; the NIC driver's own probe, real-hardware-gated).
5. No aliasing below 1 MB. — ✅ folded into gate 1 (A20 held) + the distinct-signature round-trip.
6. Boundary/alignment constraints honored. — ✅ `DMA_ST_CONSTRAINT`.
7. Interrupt-disabled LOADALL copy windows are bounded. — ✅ structural: the `xmem_*`
   primitives are CLI'd and ≤ 64 KB by construction, not a runtime variable.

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
