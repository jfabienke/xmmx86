# XMMx86

**A complete XMS / EMS / UMB memory manager for DOS on 8088 through 386+ — one driver, no vendor TSR, talking straight to the silicon.**

XMMx86 (`XMMX86.SYS`) is a single real-mode DOS device driver that gives an 8088, 8086, 80286, or 386-and-later PC the full complement of DOS memory services — extended memory (XMS/HMA), expanded memory (LIM EMS 4.0), and upper-memory blocks (UMBs) — **without loading a stack of vendor drivers**. Where the classic setup is `HIMEM.SYS` + `EMM386`/`QEMM`/`386MAX` + a per-board EMS TSR, XMMx86 is one binary that reverse-engineers what all of those did and drives the hardware directly.

Every hardware interface it speaks was **reverse-engineered from the original drivers for interoperability** and cross-checked against register-accurate emulation ([86Box](https://86box.net)) and datasheets — never guessed. See [`NOTICE.md`](NOTICE.md) for the legal basis; **no vendor binaries are redistributed here.**

- **One binary, three eras.** The same `XMMX86.SYS` runs on an 8088 XT, a 286 AT, and a 386+; capabilities light up per CPU (the XMS/LOADALL paths need a 286, the EMS engine is 8086-clean).
- **Driver-bypass by design.** EMS page maps are *JIT-emitted* as branchless real-mode `OUT` sequences — no `INT 67h` dispatcher, no resident vendor TSR.
- **Tiny, provable resident.** The lean resident is **22,394 bytes, byte-for-byte reproducible** (`sha256` prefix `96d822105d626532`); every optional capability lands in a reclaimable INIT-time blob or an opt-in build, so the default footprint never moves.
- **Validated, honestly.** 1,095 host assertions plus end-to-end runs on emulated period hardware — with a clear line drawn between what is emulator-proven and what is host-golden pending real silicon.

> **XMMx86 vs. [fabiXMM](https://github.com/jfabienke/fabiXMM) — which one do I want?**
> Use **XMMx86** for **8088 / 8086 / V20 / 286** machines (real-mode `LOADALL`, hardware ISA/chipset EMS 4.0) or on **386+** when you want XMS + shadow-RAM/PCI UMBs with **zero V86 mode**. For **386+ through Pentium and modern UEFI PCs** needing a 32-bit Ring-0 V86 monitor, zero-conventional-RAM drivers, VxD/WDM hosting, or Ring -1 `fabiVISOR`, see sister project **[fabiXMM](https://github.com/jfabienke/fabiXMM)**.

---

## Download

Prebuilt binaries are on the [**latest release**](https://github.com/jfabienke/xmmx86/releases/latest). Each zip holds `XMMX86.SYS`, install notes, and the license; `SHA256SUMS.txt` covers every asset.

| Download | `XMMX86.SYS` | Contains |
|---|---|---|
| [**`xmmx86-default.zip`**](https://github.com/jfabienke/xmmx86/releases/latest/download/xmmx86-v0.1.0-default.zip) | 31,644 B | **Start here.** XMS/HMA/A20 + chipset shadow-RAM UMBs (~20 families) |
| [`xmmx86-full.zip`](https://github.com/jfabienke/xmmx86/releases/latest/download/xmmx86-v0.1.0-full.zip) | 56,382 B | Default + PCI host-bridge UMBs (24 families / 284 chips) + the LIM EMS 4.0 provider |
| [`xmmx86-lean.zip`](https://github.com/jfabienke/xmmx86/releases/latest/download/xmmx86-v0.1.0-lean.zip) | 21,400 B | Reference resident, no chipset UMB provider — the reproducible-build gate |

The `.SYS` sizes differ but **the resident footprint does not** — every capability above ships as an INIT-time blob DOS reclaims after install, so resident cost is set by CPU tier alone (`2885 / 7666 / 7878` bytes for 8088 / 286 / 386+).

Install it as the **first** memory driver in `CONFIG.SYS`, ahead of anything that wants XMS or EMS — and don't load `HIMEM.SYS`, `EMM386`, `QEMM`, or a vendor EMS TSR alongside it:

```
DEVICE=C:\XMMX86.SYS
```

`DMANIC=1` (XDMABUF DMA-safe reservation) and `CACHE=1` (slow-RAM-board caching) are opt-in and mutually exclusive, so they ship in no prebuilt asset — [build from source](#build) for those.

---

## Features

### Extended memory — XMS 3.0 / HMA / A20
- **XMS core**: Get Version, query/allocate the **HMA**, and the full extended-memory-block API — allocate, free, **lock**, **move**, **realloc**, and query largest/total free.
- **A20 gating, reference-counted**, via whichever method the machine offers: keyboard-controller, **fast-A20 (port 92h)**, or C&T chipset control.
- **Correctness-first mover** on `INT 15h/AH=87h`, with a **286 LOADALL** fast path where it's safe and a 386 unreal-mode path where available.
- **Load-high**: the driver frees conventional memory by relocating its own resident into a UMB or the HMA at INIT.

### Expanded memory — LIM EMS 4.0, JIT engine
A descriptor-driven engine drives bank-switched EMS boards by **emitting the map code at run time** instead of interpreting a board table. **14 boards** across **5 emitter families**:

| Emitter family | Register protocol | Boards |
|---|---|---|
| `EMIT_CONSECUTIVE` | `port = base + W` | Lo-tech 2 MB EMS, PicoMEM |
| `EMIT_HIGH_OFFSET` | `port = base \| (W<<14)`, `AL = page \| enable` | Intel Above Board Plus / Plus 8, Micro Mainframe EMS-5150T, Everex EV-165A / EV-159, BocaRAM/XT, **BocaRAM/AT** |
| `EMIT_AST_RAMPAGE` | window-bank select + per-map commit | AST RAMpage! 286 (EEMS / EMS 4.0), RAMpage/XT |
| `EMIT_INDEX_DATA` | index port selects window, data port = page | **motherboard-chipset EMS** — C&T NEAT, Headland HT12/HT18 |
| `EMIT_KINGSTON_C631` | contiguous base-port mapper | Kingston KTM-16AT (C&T 82C631 hardware EMS) |

Adding a board is **data, not code** — a `board_descriptor_t` plus an emitter family. Every emitter is checked byte-for-byte against a golden vector: the exact opcodes the original driver produced for the same mapping.

### Upper memory — UMBs from three independent sources
- **Chipset shadow-RAM UMBs** — the real-mode QEMM/386MAX technique: detect the motherboard chipset and re-map its shadow RAM into the UMA as writable upper memory, **no add-in board required**. ~20 chipset families across classes `/C=02`–`/C=18`: **C&T** (SCAT 82C235, NEAT, 82C28x/30x), **VLSI** (SCAMP, TOPCAT, VL82C100/20x/311), **Headland** (HT101/102/12), **OPTi** (82C391/496/682), **SiS** (82C382/85C310/85C401), **SUNTAC**, **ETEQ**, **Forex**, **Zymos**, **TI TACT83442**.
- **PCI host-bridge shadow UMBs** — the UMBPCI technique on 386+/486/Pentium: **24 PCI chipset families / a 284-chip table** (Intel PAM, VIA, SiS, ALi), via PCI BIOS `INT 1Ah` with a `0xCF8` mechanism-#1 fallback.
- **Board-backed UMA** — pin an EMS/RAM board's pages into the UMA to present large writable UMBs.

Every UMB is **write/read-back verified before it's handed out**, so a machine with no backing DRAM at that address silently gets zero UMBs — never corruption.

### DMA-safe extended memory (for ISA bus-master NICs)
An **XDMABUF** allocator hands out DMA-reachable buffers in extended memory below 16 MB, honoring the 15–16 MB ISA memory hole, so an ISA bus-master NIC can DMA straight into extended memory. On a cached 286/386 it marks the buffer **non-cacheable** at the chipset (SCAMP / SCAT / Forex) to keep it coherent under a non-snooping cache.

### Serve XMS from an EMS board, and cache a slow RAM board
- **XMS-over-EMS** — on a machine whose only extra memory is a bank-switched EMS board, XMMx86 can serve XMS handles out of it (with lock-time migration).
- **RAM-board caching** — for a slow linear RAM board, calibrate its speed at INIT and migrate locked blocks toward the fast region.

---

## CPU support — one binary, three tiers

XMMx86 detects the CPU at INIT and installs the matching engine tier. There are no separate builds: the same `XMMX86.SYS` boots on an XT and on a Pentium, and each tier is a *superset* of the one below.

| CPU | Tier | Resident | What it adds |
|---|---|---|---|
| **8088 / 8086** | 0 | 3,061 B | LIM EMS 4.0 JIT engine; chipset- and board-backed UMBs. (No XMS — these machines have no extended memory.) |
| **80286** | 1 | 8,162 B | **+ XMS 3.0**: HMA, A20 (reference-counted), extended-memory blocks (alloc/lock/move/realloc); the `INT 15h/87h` mover with a **286 LOADALL** fast path, moving in ≤ 64 KB passes. |
| **386 / 486 / Pentium+** | 2 | 8,230 B | **+ 386 unreal-mode ("big real") mover** — flat 32-bit addressing moves extended memory in a **single pass**, with no LOADALL and no BIOS round-trip; **+ PCI host-bridge shadow UMBs** (24 chipset families / 284 chips, via `INT 1Ah` or `0xCF8`); 32-bit chipset I/O paths; and DMA-span DRAM verification. |

**On 386+ specifically**, that means the fastest extended-memory path (unreal-mode flat moves), the widest UMB coverage (chipset shadow RAM **plus** PCI host bridges — so 486/Pentium boards with Intel PAM / VIA / SiS / ALi bridges get upper memory with no `EMM386` and no V86 mode), and the DMA-safe buffer verification. XMMx86 remains a **real-mode** driver: it never puts the *system* into V86 mode the way `EMM386`/`QEMM` do (unreal-mode setup dips into protected mode only long enough to load a flat descriptor, then returns to real mode). It therefore doesn't take over the machine, and leaves the CPU free for a DOS extender or other client.

---

## How it works

The conventional EMS stack is three layers deep: application → `INT 67h` → vendor TSR → hardware. XMMx86 collapses it:

- **No vendor driver resident.** The board is programmed directly — no `EMMXXXX0` device, no API dispatcher to walk per call.
- **Mapping code is *generated*, not interpreted.** A page remap is a handful of immediate `OUT`s emitted into a small buffer — `PUSHF / CLI / MOV / OUT DX,AL / … / POPF / RET` — with the port and value baked in as constants. No branches, no lookups at map time.

For the AST RAMpage 286, the verified primitive is literally:

```
BASE|0xC000 <- window_idx << 2     ; window select
BASE|0xC001 <- attribute byte      ; mapping attribute
BASE        <- (page << 2) | 2     ; physical DRAM page, bit1 = active
BASE|0x4001 <- 1                   ; commit / enable
```

…emitted as hardcoded immediates, reproducing the original driver's opcodes byte-for-byte.

```
                 application / DOS
                        │
     XMS  ┌─────────────┼─────────────┐  EMS
   (HMA,  │        UMB provider       │  (LIM 4.0)
   A20,   │  chipset ⇆ PCI ⇆ board    │
   EMB)   └─────────────┼─────────────┘
                        │
              bd_synthesize_map()  ──►  JIT emitters
                        │                   │  branchless real-mode OUTs
                        ▼                   ▼
          ┌───────────────────────────────────────┐
          │  ISA / chipset / PCI register writes  │
          └───────────────────────────────────────┘
```

More detail: [`docs/XMMX86_DESIGN.md`](rampage-jit/docs/XMMX86_DESIGN.md), [`docs/EMS_DESIGN.md`](rampage-jit/docs/EMS_DESIGN.md), [`docs/JIT_FRAGMENTS.md`](rampage-jit/docs/JIT_FRAGMENTS.md), [`docs/DMA_NIC_ARCHITECTURE.md`](rampage-jit/docs/DMA_NIC_ARCHITECTURE.md).

---

## Build

Prebuilt binaries are under [Download](#download); build from source to change a knob, or to reproduce the lean resident byte-for-byte.

The driver builds with **Open Watcom C** (16-bit real mode) and **NASM**; the verification harness also builds on a host C compiler (clang/gcc).

```sh
cd rampage-jit

# lean default resident (byte-identical: 22394 B / 96d822105d626532)
NOCHIP=1 ./build_loadhigh.sh

# default build: adds the chipset shadow-UMB blob (INIT-only, 0 resident bytes)
./build_loadhigh.sh

# host byte-verification (no DOS needed) — 1095 assertions
./host_test.sh
```

Capabilities are composable build knobs; the **resident stays byte-identical** because each lands in a reclaimable INIT blob or an opt-in path:

| Knob | Adds |
|---|---|
| *(default)* | chipset shadow-RAM UMBs (`CHIP`; `NOCHIP=1` for the lean build) |
| `PCI=1` | PCI host-bridge shadow UMBs (composable with `CHIP`) |
| `EMS=1` | the LIM 4.0 EMS provider blob |
| `CACHE=1` | slow-RAM-board caching (board-flavored tier engines) |
| `DMANIC=1` | XDMABUF DMA-safe reservation (`RESVKB=` sizes it) |

Resident footprint is tiered by CPU (`3061 / 8162 / 8230` engine bytes for 8088 / 286 / 386+); see [`docs/RESIDENT_FOOTPRINT.md`](rampage-jit/docs/RESIDENT_FOOTPRINT.md).

---

## Validation

Two reproducible levels, with an honest line between them:

- **Host byte-verification — 1,095 assertions.** Emitters and models build as portable C and assert every synthesized block matches its golden vector, plus the XMS engine, chipset/PCI UMB logic, DMA layer, and the 8-/16-bit board pairs.
- **End-to-end on 86Box.** Live bank-switch, shadow-UMB, and XMS round-trips on emulated period hardware.
  - **Emulator-proven:** the EMS board emitters (per-board profiles), the chipset shadow UMBs (NEAT, SCAT, SCAMP), and the PCI UMBs (Intel 430VX).
  - **Host-golden + real-iron-gated:** the DMA-coherency (NC) marking and autonomous-DMA paths — 86Box models neither the NC registers nor autonomous bus-master DMA, so these are in place and host-tested but await real hardware to prove.

Details: [`docs/XMS_VALIDATION.md`](rampage-jit/docs/XMS_VALIDATION.md), [`docs/BOARD_VALIDATION.md`](rampage-jit/docs/BOARD_VALIDATION.md), [`docs/CAPABILITY_MATRIX.md`](rampage-jit/docs/CAPABILITY_MATRIX.md).

---

## Supported hardware (summary)

- **EMS boards (14):** Lo-tech 2 MB, PicoMEM, Intel Above Board Plus / Plus 8, Micro Mainframe EMS-5150T, Everex EV-165A / EV-159, AST RAMpage! 286 / RAMpage/XT, BocaRAM/XT / BocaRAM/AT, Kingston KTM-16AT, and the C&T NEAT / Headland HT12/HT18 motherboard-chipset EMS.
- **Chipset UMB families (~20):** C&T, VLSI, Headland, OPTi, SiS, SUNTAC, ETEQ, Forex, Zymos, TI — see [`docs/EMS_BOARD_CATALOG.md`](rampage-jit/docs/EMS_BOARD_CATALOG.md) and the per-chipset records in [`docs/re/`](rampage-jit/docs/re/).
- **PCI host bridges (24 families / 284 chips):** Intel, VIA, SiS, ALi.

---

## Repository layout

```
xmmx86/
├── rampage-jit/          the driver + engines (one flat dir):
│   ├── xms*.{c,h}        XMS: core/dispatcher, A20, HMA, EMB, UMB
│   ├── xmmx86.asm        XMMX86.SYS resident device driver
│   ├── loadall.asm       286 LOADALL fast mover
│   ├── jit.c board.{h,c} EMS JIT emitters (descriptor-driven)
│   ├── ck286.c ck_*.c    chipset shadow-UMB engine (C&T/VLSI/OPTi/SiS/…)
│   ├── ck_pci.c          PCI host-bridge shadow UMBs
│   ├── dma*.{c,h}        XDMABUF DMA-safe allocator + NC coherency
│   ├── mm_provider.*     board ⇆ chipset ⇆ PCI ⇆ extended source seam
│   ├── boardmap.c        live 86Box validator
│   └── docs/             design, validation, catalogs + re/ RE records
├── LICENSE               MIT
└── NOTICE.md             reverse-engineering basis + third-party notice
```

---

## Provenance, license & intent

A preservation / interoperability project: the board and chipset models are derived by reverse engineering legacy drivers **for interoperability** (EU Software Directive Art. 6) and from published source, so vintage hardware can run without its long-orphaned software stack. Only the register/behavioral information needed for interoperability was extracted; **no vendor code, binaries, or ROM images are redistributed here.** Per-device findings are recorded in [`docs/re/`](rampage-jit/docs/re/); the full legal notice is in [`NOTICE.md`](NOTICE.md).

**License: [MIT](LICENSE) © 2026 John Fabienke.**

Product and company names (Intel, AST, Everex, Boca, Lo-tech, Kingston, C&T, VLSI, Headland, OPTi, SiS, TI, …) are trademarks of their respective owners, used nominatively to identify the hardware each interface targets.

---

_Last updated: 2026-07-07 22:35 CEST_
