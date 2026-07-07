# XMMx86 — a hardware-bypass extended/expanded-memory toolkit for the 8088–286 era

> Drive 1980s memory hardware **directly from synthesized machine code** — no
> vendor driver, no `INT 67h` / `INT 2Fh` software layer between the program and
> the silicon. Reverse-engineered from the original drivers, validated on
> register-accurate emulated hardware.

**XMMx86** is two halves that share one philosophy — *bypass the driver, talk to
the hardware directly*:

- **An XMS manager for the 286** (`XMMX86.SYS`) — extended memory above 1 MB:
  Get Version, HMA, the A20 line (KBC / fast-A20 port 92h / C&T NEAT chipset, all
  reference-counted), UMBs, and extended-memory blocks (alloc/lock/move/realloc),
  with a correctness-first INT 15h/87h mover and a **286 LOADALL** fast path. Plus
  a **DMA-safe allocation layer** (`dma.h`) so an ISA bus-master NIC can DMA
  straight into extended memory below 16 MB.
- **A JIT EMS engine** (`rampage-jit`) — drives bank-switched EMS expansion
  boards by emitting branchless real-mode `OUT` primitives at run time instead of
  calling `REMM.SYS` / `EMM.SYS` / the LIM `INT 67h` API. Register encodings were
  lifted by disassembly from the vendors' own drivers and cross-checked against
  the manuals and a register-accurate emulator.

Target hardware spans the whole 16-bit-and-below era: **8088, 8086, and 80286**
(only the XMS / LOADALL paths require a 286; the EMS engine is 8086-clean, `-0`).
The XMS engine is host byte-verified (281 tests) and validated on 86Box
(`xmscheck` 9/9 against real extended memory); the rest below documents the EMS
JIT engine. See `rampage-jit/docs/XMS_VALIDATION.md` for the XMS results.

---

## Why this is interesting

The conventional EMS stack is three layers deep: application → `INT 67h` → vendor
TSR/driver → hardware. Each layer was written for a world of 4.77 MHz CPUs and
defensive, table-walking dispatchers. The `rampage-jit` EMS engine collapses all of it:

- **No driver resident in memory.** The board is programmed directly. There is no
  `EMMXXXX0` device to load, no 32-entry API dispatcher to walk, no NMI-guarded
  context-copy interpreter to run per call.
- **The mapping code is *generated*, not interpreted.** A page remap is a handful
  of immediate `OUT`s emitted into a 64-byte buffer — `PUSHF / CLI / MOV / OUT
  DX,AL / … / POPF / RET` — with the port and value baked in as constants. No
  branches, no descriptor lookups at map time.
- **One engine, every board.** A single `board_descriptor_t` plus an *emitter
  family* describes any bank-switched EMS card. Adding a new board is data, not
  code.
- **Byte-for-byte provable.** Every emitter is checked against a golden vector —
  the exact opcode bytes the original driver emits for the same mapping — so
  "bypass the driver" never means "guess what the driver did."

The result is the smallest possible path from *"map logical window W to physical
page P"* to *the bus cycle that makes it happen*.

---

## How it works

### The JIT core (`rampage-jit/jit.c`)

Each emitter writes a self-contained, position-independent real-mode block into a
caller-supplied buffer and returns its length (`0` on out-of-range input). The
blocks **preserve the caller's interrupt flag** (`PUSHF/CLI … POPF`) and end in a
near `RET`, so they're invoked by a near `CALL` from the same segment — or, for
the on-hardware test path, patched to a far `RET` (`0xC3 → 0xCB`) and far-called.

For the AST RAMpage 286, the verified primitive is literally:

```
BASE|0xC000 <- window_idx << 2     ; window select
BASE|0xC001 <- attribute byte      ; mapping attribute
BASE        <- (page << 2) | 2     ; physical DRAM page, bit1 = active
BASE|0x4001 <- 1                   ; commit / enable
```

…emitted as hardcoded immediates. No allocation, no relocation table, no
run-time arithmetic the assembler couldn't have done.

### The board model (`rampage-jit/board.{h,c}`)

One struct describes the card; an `emitter_family_t` decides how a `(window,
page)` pair becomes register writes:

| Emitter family | Register protocol | Boards |
|---|---|---|
| `EMIT_CONSECUTIVE` | `port = base + W`, write raw page | Lo-tech 2MB EMS, smbaker, PicoMEM clones |
| `EMIT_HIGH_OFFSET` | `port = base \| (W<<14)`, `AL = page \| enable(0x80)` | Intel Above Board Plus / Plus 8 |
| `EMIT_AST_RAMPAGE` | high-nibble bank select + per-map commit | AST RAMpage 286 (EEMS / EMS 4.0) |
| `EMIT_INDEX_DATA` | index port selects W, data port = page | *(reserved — Everex EV-159 class)* |

A descriptor carries the base port, frame segment, window count, page limits,
commit model (`COMMIT_NONE` / `ENABLE_ONCE` / `PER_MAP`), unmap value, and a
`bus_width` field (8 or 16). That last field is a deliberate **test gate**: the
Intel Above Board Plus (16-bit ISA) and Plus 8 (8-bit ISA) share *one* emitter and
differ only in `bus_width`, which lets the project ask — and answer on emulated
hardware — *"does the 16-bit board's protocol survive an 8-bit slot?"*

### The layered picture

```
            application / test harness
                      │
        ┌─────────────┴──────────────┐
        │   mm_provider (source seam) │   board RAM ⇆ chipset RAM
        └─────────────┬──────────────┘
          ┌───────────┴───────────┐
   board adapter              chipset adapter
   (board_descriptor_t)       (C&T NEAT CS8221:
        │                      shadow RAM, A20)
        │
   bd_synthesize_map()  ──►  JIT engine (jit.c)
        │                         │
        │                emits branchless real-mode opcodes
        ▼                         ▼
   ┌───────────────────────────────────────┐
   │  ISA bus: window-select + page regs    │
   │  (8-bit or 16-bit data path)           │
   └───────────────────────────────────────┘
```

A `mm_provider` seam abstracts *where* memory comes from, so the same engine
covers both add-in EMS boards and motherboard chipsets that can carve UMB/shadow
RAM (the C&T NEAT CS8221 path: shadow-region control + A20 gating).

---

## Reverse-engineering provenance

The whole point is fidelity to real silicon, so every board model is triangulated
against the vendor's own driver, the board manual, and a register-accurate
emulator (86Box `isamem.c`). The analyses live beside the engine:

Every finding is recorded — in the author's own words, register maps and behavior only,
**no vendor code or binaries** — under `rampage-jit/docs/re/` (see [`NOTICE.md`](NOTICE.md)):

| Board / chipset | Source studied | Method | Findings record |
|---|---|---|---|
| **AST RAMpage! 286** | `REMM.SYS` v4.31 | radare2 disassembly → register map | `docs/re/ast-remm431.md` |
| **Intel Above Board Plus 8** | `EMM.SYS` | callgraph → leaves-up annotation | `docs/re/intel-aboveboard.md` |
| **Intel Above Board Plus (16-bit)** | `EMM.SYS` | bus-width comparison vs Plus 8 | `docs/re/intel-aboveboard-plus16.md` |
| **Lo-tech 2MB EMS** | `LTEMM` driver source (BSD-3) | source-confirmed register layout | `docs/re/lotech-ltemm.md` |
| **C&T NEAT / SCAT / SCAMP / …** | chipset probe / shadow + A20 | detect + shadow-RAM + A20 control | `docs/re/` (per-chipset records) |

> To reproduce or extend any of this you must obtain the relevant vendor binaries
> yourself, from a source you are licensed to use — none are distributed here.

Highlights from the RE:

- **AST RAMpage 286** is a *map-anywhere* EMS 4.0 board: window = `seg >> 10`, a
  9-bit physical page (8 MB), high-nibble register banking, and a per-map commit
  at `BASE|0x4001`. The emitter reproduces REMM's opcodes byte-for-byte.
- **Intel's EMM.SYS** doesn't open-code each board — it runs a **byte-code
  interpreter over board primitives**, driven by per-variant scripts, which is how
  one binary covers Plus 8 / Plus / Matched Memory / piggyback. The full LIM 4.0
  `INT 67h` table (functions `0x40–0x5F`) and the NMI-guarded map+copy routine are
  fully annotated.
- **Lo-tech's** consecutive-port layout is *confirmed from published source* —
  including the historical detail that Tsourikov's 1988 original used a
  high-offset (`ADD BX,4000h`) scheme that Lo-tech re-laid as consecutive.

---

## Validation

Two independent levels, both reproducible:

**Host byte-verification — 104 tests.** The emitters build as portable C
(`__WATCOMC__`-guarded) and run on the dev machine, asserting every synthesized
block matches its golden vector exactly. Covers the emitter table, the provider
seam, the NEAT chipset model, UMA mapping, and the 8-bit/16-bit board pair (the
Plus 8 must emit *byte-identical* opcodes to the Plus, differing only in
`bus_width`).

```sh
bash rampage-jit/host_test.sh      # 104 assertions, host toolchain (clang/gcc)
```

**Live hardware-path validation on 86Box.** `boardmap.exe` JIT-emits a map
primitive, far-calls it on the emulated card, and runs a real **bank-switch test**:
map two physical pages into one window, write distinct patterns, and confirm each
page keeps its own content across remaps.

| Board | Emitter | 86Box card | Result |
|---|---|---|---|
| Lo-tech 2MB EMS | `EMIT_CONSECUTIVE` | `lotechems` @ 0x260 / E000 | ✅ **PASS** |
| Intel Above Board | `EMIT_HIGH_OFFSET` | `iab` @ 0x258 / C000 | ✅ **PASS** |
| AST RAMpage 286 | `EMIT_AST_RAMPAGE` | `rampage` @ 0x218 | ⚠️ golden-verified; live cross-check blocked* |

\* 86Box's `rampage` card models the fixed-frame RAMpage/**XT**, not the
map-anywhere RAMpage **286** this project reverse-engineered — an emulator-coverage
gap, not an engine defect. The emitter remains byte-exact against REMM's own
output; a true live cross-check needs the physical board. Same class of limit as
the Above Board byte-lane and NEAT shadow carve-out cases, all documented in
`rampage-jit/docs/`.

---

## Repository layout

```
xmmx86/
├── rampage-jit/            the engines + drivers (one flat dir):
│   ├── xms*.{c,h}          XMS manager: core/dispatcher, A20, HMA, EMB, UMB
│   ├── xmmx86.asm          XMMX86.SYS resident device driver (INT 2Fh)
│   ├── xms_loadall.* loadall.asm   286 LOADALL fast mover
│   ├── ext_mem.c           extended-memory sizing + MM_PROV_EXTENDED
│   ├── dma.h / dma_alloc.c DMA-safe (XDMABUF) allocator for ISA bus-master NICs
│   ├── jit.c board.{h,c}   EMS JIT emitters (descriptor-driven, all families)
│   ├── boardmap.c xmscheck.c  live 86Box validators (EMS / XMS)
│   ├── ck286.c ck_io.c     C&T NEAT CS8221 chipset path
│   ├── mm_provider.*       board ⇆ chipset ⇆ extended source seam
│   └── docs/
│       ├── re/             per-board / per-chipset RE findings records
│       └── *.md            XMS_VALIDATION, BOARD_VALIDATION, DMA_NIC_ARCHITECTURE, …
├── LICENSE                 MIT
└── NOTICE.md               reverse-engineering basis + third-party notice
```

---

## Build & run

The engine targets **Open Watcom C** (16-bit real mode) with **NASM** for the
hand-written primitives; the verification harness also builds on a host C
compiler.

```sh
# DOS / real-mode build (Open Watcom + NASM on PATH)
cd rampage-jit && wmake          # → test.exe, provtest.exe, boardmap.exe, …

# host byte-verification (no DOS needed)
bash rampage-jit/host_test.sh

# live board path on 86Box (headless)
#   boardmap {lotech | aboveboard | ast}
```

Reverse-engineering reproduction uses **radare2** (`r2 -a x86 -b 16 -i names.r2
<driver>`); the `names.r2` scripts re-apply every function name and annotation.

---

## Status & roadmap

- ✅ JIT engine + four-family board model; 8088/8086/286 codegen
- ✅ AST RAMpage 286, Intel Above Board Plus/Plus 8, Lo-tech 2MB — reverse-engineered & modeled
- ✅ 104 host tests; Lo-tech + Above Board live-validated on 86Box
- ✅ C&T NEAT CS8221 chipset path (shadow RAM + A20)
- ◻️ 8088 live validation on a PC/XT (`ibmxt`) machine — prove the 8-bit slot end-to-end
- ◻️ AST RAMpage-286 / Above-Board byte-lane live cross-check (needs real hardware)
- ◻️ `EMIT_INDEX_DATA` family (Everex EV-159 class)

---

## Provenance & intent

This is a preservation / interoperability project: the board and chipset models are
derived by reverse engineering legacy drivers **for interoperability** and from
published source, in service of running vintage hardware without its long-orphaned
software stack. Only the register/behavioral information needed for interoperability
was extracted; **no vendor code, binaries, or ROM images are redistributed here.**
See [`NOTICE.md`](NOTICE.md) for the legal basis (EU Software Directive Art. 6) and
third-party trademark notice.

## License

[MIT](LICENSE) © 2026 John Fabienke. The reverse-engineering records under
`rampage-jit/docs/re/` are original descriptive work covered by the same license;
they describe third-party hardware interfaces but contain no third-party code.

---

_Note: the technical sections above describe the EMS-JIT core and predate the later
chipset-UMB, PCI-UMB, and DMA-safe-memory work — see `rampage-jit/docs/` for the
current, fuller picture. Last content refresh of this file: 2026-07-07._
