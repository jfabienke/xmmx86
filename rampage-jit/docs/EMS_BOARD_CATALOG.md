# ISA EMS RAM-board catalog — period hardware reference

_Status: **REFERENCE.** A catalog of the ISA expanded-memory boards XMMx86's
board layer targets, classified for the tier-0 EMS provider (#78) board-
recognition work. Last updated: 2026-07-02 22:20 CEST._

> **For the at-a-glance "what does XMMx86 drive, and how" view**, see
> [`CAPABILITY_MATRIX.md`](CAPABILITY_MATRIX.md) (vendor/model × capability, with
> validation tiers). This catalog is the wider period survey; the matrix is the
> supported-board summary.

> **Cross-project synergy (2026-07-02).** The sibling `3com-pktdrv` packet driver
> plans an XMS-DMA extension (its `docs/09-xms-dma-ext.md`) whose 286 path requires
> an XMS provider for NIC receive buffers (its prerequisite table says "HIMEM.SYS
> loaded"). On board-equipped 8088/286 machines **XMMX86.SYS is that provider** —
> and its planned INT 15h AH=87h copies can ride XMS Move (0Bh) instead, which on a
> 0-ext machine transparently reaches board-backed EMBs through the windowed walk.
> The two projects also now share the JIT-fragment discipline (`JIT_FRAGMENTS.md`).

This is the *catalog* (the universe of boards + how each maps onto our model).
It complements — does not replace — the design and validation notes:

- [`EMS_DESIGN.md`](EMS_DESIGN.md) — the INT 67h provider design + RBIL conformance.
- [`ISA_BOARD_MEMORY.md`](ISA_BOARD_MEMORY.md) — design proposal for serving memory out of a board.
- [`BOARD_VALIDATION.md`](BOARD_VALIDATION.md) — live 86Box validation of the emitters.
- [`HARDWARE_INTERFACE.md`](HARDWARE_INTERFACE.md) — RAMpage! 286 register cheat-sheet.

**Sources.** The period catalog is the COMPUTE! magazine *Memory Expansion
Boards* buyer's guide, Issue 112, September 1989
(`atarimagazines.com/compute/issue112/Memory_Expansion_Boards.php`). It gives
manufacturer, capacity, advertised EMS version, and bus width — **not** the I/O
register map. Register-level detail comes from per-board reverse-engineering
(`lotech-analysis/`, `aboveboard-analysis/`, `remm-analysis/v431/`), the
published board sources, and the 86Box card models.

---

## 1. The classification lens

Every board below is annotated against five axes that map directly onto our code.

### 1.1 EMS spec version (advertised)

| Version | Year | What it adds | Tier-0 stance |
|---|---|---|---|
| EMS 3.0 | 1985 | 4×16 KB windows in one 64 KB UMA frame | backed |
| EMS 3.2 | 1986 | the de-facto baseline; same frame model | **fully backed** |
| EEMS | 1986 | Enhanced EMS (AST/Quadram/Ashton-Tate): map into conventional + more registers | report-only |
| EMS 4.0 | 1987 | up to 32 MB, map-multiple, move/exchange, mappable-array discovery | **report `0x40`, back the detection-safe subset** |

Why a 4-window XT board reports 4.0 but backs only a subset is in §5.1.

### 1.2 Bus width → tier

The driver is one binary spanning three CPU tiers (#77). Board-EMS is **tier-0
only** — on 286+ the driver provides XMS instead (the CPU+chipset reach extended
memory directly via LOADALL/unreal). So bus width decides relevance:

| Bus | Slot | Machine | Provider | This catalog |
|---|---|---|---|---|
| 8-bit | XT/8-bit ISA | 8088/8086 (tier-0) | **board-EMS (#78)** | §3 — in scope |
| 16-bit | AT/16-bit ISA | 286/386 (tier-1/2) | XMS | §4 — out of scope for board-EMS |

### 1.3 `slot_compat` (eligibility enum — proposed for `board_descriptor_t`)

The gate that decides whether a recognized board may serve EMS on a tier-0 8-bit slot:

| `slot_compat` | Meaning | Tier-0 eligible? |
|---|---|---|
| `BUS8` | native 8-bit card; works in any slot | ✅ provision |
| `BUS16_FALLBACK` | 16-bit card with an 8-bit mode (jumper/auto) | ✅ provision |
| `BUS16_ONLY` | true 16-bit card; needs a 16-bit AT slot | ❌ decline + advise |

### 1.4 Emitter family (`board.c`)

How a board's bank-switch primitive is JIT-synthesized. Three families cover the
catalog:

- **`EMIT_CONSECUTIVE`** — N page registers sequential from `io_base`;
  `OUT base+window, page`. (Lo-tech, PicoMEM, most simple XT boards.)
- **`EMIT_HIGH_OFFSET`** — register at `base | (window<<14)`; value `page|enable`.
  (Intel Above Board family.)
- **`EMIT_AST_RAMPAGE`** — absolute-UMA window encoding (`window = seg>>10`),
  9-bit page, per-map commit. (AST RAMpage 286.)

### 1.5 Validation tier — what we can actually test pre-hardware

| Tier | Meaning |
|---|---|
| **host-model** | logic host-tested behind the `io_read/write_byte` + `uma_read` seams against our register *model* |
| **86Box** | end-to-end in an emulated card (probe → frame → INT 67h → real bank-switch) |
| **real-iron** | only confirmable on the physical board |

---

## 2. Modeled today (`board.c`)

The descriptors that already exist, with their exact values, and where each
stands on validation (per [`BOARD_VALIDATION.md`](BOARD_VALIDATION.md)).

| Descriptor | Emitter | `io_base` | `frame_seg` | windows | `max_page` | bus | `slot_compat` | Validation |
|---|---|---|---|---|---|---|---|---|
| `board_lotech_2mb` — Lo-tech 2MB EMS | `EMIT_CONSECUTIVE` | `0x260` | `0xE000` | 4 | 127 | 8 | `BUS8` | **86Box ✅** (`lotechems`) + host-model |
| `board_picomem_ems` — PicoMEM (EMS) | `EMIT_CONSECUTIVE` | `0x268` | `0xE000` | 4 | 255 | 8 | `BUS8` | host-model (no 86Box card) |
| `board_above_board_plus8` — Intel Above Board Plus 8 | `EMIT_HIGH_OFFSET` | `0x258` | `0xC000` | 4 | 127 | 8 | `BUS8` | host-model (8-bit twin of `iab`) |
| `board_above_board_plus` — Intel Above Board Plus | `EMIT_HIGH_OFFSET` | `0x258` | `0xC000` | 4 | 127 | 16 | `BUS16_ONLY` | **86Box ✅** (`iab`) |
| `board_ast_rampage286` — AST RAMpage 286 | `EMIT_AST_RAMPAGE` | `0x218` | — (UMA-absolute) | 64 | 511 | 16 | `BUS16_ONLY` | golden-vector only; **86Box ⚠️ blocked** (`rampage` models the XT variant) |
| `board_kingston_ktm16at` — Kingston KTM-16AT | `EMIT_KINGSTON_C631` | `0x208` | `0xE000` (cfg) | 4 | 1023 | 16 | `BUS16_ONLY` | **RE'd from `KTCEMM.SYS`** (map/unmap/probe, gates closed); a Kingston/C&T `base+2/+3/+4` mapper, not high-offset; **now in `bd_detect`** (286+); host-model only — §4.1 |
| `board_ct_neat` — C&T 82C631 chipset EMS (NEAT) | `chipset_enable` + `EMIT_KINGSTON_C631` | `0x258` (prog) | `0xD000` (prog) | 4 | 1023 | 16 | `BUS16_FALLBACK` | **RE'd from `KTCEMM.SYS` native chipset path**: 0x22/0x23 DETECT (reg 0x6D writable) + PROGRAM (reg 0x6D frame\|base) + ENABLE (reg 0xB0) at INIT (`bd_chipset_enable`); once enabled it presents a Kingston window so the map reuses `EMIT_KINGSTON_C631`. Motherboard-chipset EMS, not an add-in board. **in `bd_detect`** (286+); host-golden only (no 82C631 emulator) — see [`re/ct-neat-82c631.md`](re/ct-neat-82c631.md) |
| `board_ast_rampagext` — AST RAMpage/XT | `EMIT_HIGH_OFFSET` | `0x218` | `0xE000` | 4 | 127 | 8 | `BUS8` | **86Box `rampage` ✅** — the XT variant 86Box emulates is a PLAIN high-offset card, NOT the absolute-window EEMS of board_ast_rampage286. **Closes the "AST 86Box ⚠️" gap** (validatable AST board). `start=0` config for EMS-only. See [`re/ast-rampagext.md`](re/ast-rampagext.md) |
| `board_boca_ramxt` — BocaRAM/XT | `EMIT_HIGH_OFFSET` | `0x268` | `0xD000` | 4 | 127 | 8 | `BUS8` | **86Box `brxt` ✅** — RESOLVES a doc discrepancy: high-offset, NOT consecutive (consecutive is Lo-tech-only in isamem.c). Shares base 0x268 with PicoMEM, self-selects by decode-attr + frame-backing. See [`re/boca-ramxt.md`](re/boca-ramxt.md) |
| `board_boca_ramat` — BocaRAM/AT | `EMIT_HIGH_OFFSET` | `0x268` | `0xD000` | 4 | 127 | 16 | `BUS16_FALLBACK` | host-golden — 16-bit AT sibling of the XT; isamem routes `brat` through the AboveBoard case, so map bytes ≡ `brxt` (86Box-validated). Indistinguishable from the XT by probe → auto-detect yields the XT, `bocaat` selects it. 286 e2e pending. See [`re/boca-ramat.md`](re/boca-ramat.md) |
| `board_headland_ht18` — Headland HT12/HT18 chipset EMS | **`EMIT_INDEX_DATA`** | `0x1EC` | `0xD000` | 4 | 63 | 16 | `BUS16_FALLBACK` | **The first `EMIT_INDEX_DATA` map primitive**: `OUT 0x1EE,slot` (MAR page-register select) + `OUT 0x1EC,mr` (map-register word, bit9=enable); enabled at INIT via the CRI (`OUT 0x1ED,0`/`OUT 0x1EF,0x02`). Auto-detected by `bd_probe_headland`, **in `bd_detect`** (last; disjoint 0x1EC–0x1EF ports). Motherboard-chipset EMS. RE'd from 86Box `headland.c` + HT12MM.SYS; **86Box `quadt286` ✅** — the shipping emitter maps a page on emulated silicon (full driver e2e HT18-machine-gated). See [`re/headland-ht12.md`](re/headland-ht12.md) |

Notes:
- **Lo-tech 2MB** and **PicoMEM** are modern (2010s/2020s) retro-recreations, not in the 1989 guide; they implement the classic consecutive-register XT model and are the realistic tier-0 hardware targets.
- The two **Above Board** entries share one register model and emitter, differing only in EMS-window bus width — `Plus8` is the standing 8-bit test gate.
- **AST RAMpage 286** is a 16-bit AT board; it lives in `board.c` as the reference for the hardest emitter family. 86Box's `rampage` card models the *XT* RAMpage (fixed E0000 frame, relative windows 0–3), so it can't cross-check our 286 (map-anywhere) descriptor — golden-vector verification stands, live cross-check needs real hardware.

---

## 3. 8-bit XT catalog — tier-0 (in scope)

The boards a tier-0 8088/8086 EMS provider could encounter. From the COMPUTE!
1989 guide (PC/XT 8-bit section) plus the modern recreations.

| Board | Capacity | Advertised EMS | `slot_compat` | Emitter (likely) | Status |
|---|---|---|---|---|---|
| **Micro Mainframe EMS-5150T** | 2 MB | 3.2 | `BUS8` | **`EMIT_HIGH_OFFSET`** | **in `board.c`; 86Box `ems5150` ✅** high-offset, base {208,20A,20C,20E}, fixed D000 frame. |
| **Everex Maxi Magic EV-165A** | 2 MB | 4.0 | `BUS8` | **`EMIT_HIGH_OFFSET`** | **in `board.c`; 86Box `ev165a` ✅** high-offset twin of the EMS-5150T, base 0x258, **fixed E000 frame**. Register-identical to the Above Board Plus 8 at 0x258 → disambiguated by the frame-backing probe. Validated end-to-end (E5 E0 / E6 80 / EB AA EC 55). See [`re/everex-ev165a.md`](re/everex-ev165a.md). |
| **Everex EV-159 RAM 3000** | 3 MB | 4.0 | `BUS16_FALLBACK` | **`EMIT_HIGH_OFFSET` + `prog_frame`** | **in `board.c`; 86Box `ev159` ✅** high-offset with a **PROGRAMMABLE frame** (`bd_program_frame` sets it at INIT via odd-port frame-config; capability demo). Single 64KB frame modeled at D000; movement proven on hardware (D000→DC00). Dual-bank + >128pg = open follow-ups. See [`re/everex-ev159.md`](re/everex-ev159.md). |
| AST Rampage/2 | 2 MB | 4.0 | `BUS8` | likely `EMIT_AST_RAMPAGE` | docs/real-iron gated |
| ATD 1083 | 2 MB | 4.0 | `BUS8` | `EMIT_CONSECUTIVE` (TBD) | docs/real-iron gated |
| Boca BOCARAMXT | 2 MB | 4.0 | `BUS8` | **`EMIT_HIGH_OFFSET`** | **in `board.c`; 86Box `brxt` ✅** (see modeled table above + `re/boca-ramxt.md`) |
| DFI MEMO-2000X | 2 MB | 4.0 | `BUS8` | TBD | docs/real-iron gated |
| Fivestar XT Aboveboard | 2 MB | 4.0 | `BUS8` | likely `EMIT_HIGH_OFFSET` (AB clone) | docs/real-iron gated |
| Legacy PCEMS | 3 MB | 4.0 | `BUS8` | TBD | docs/real-iron gated |
| Longshine Ready RAM | 2 MB | 4.0/EEMS | `BUS8` | TBD | docs/real-iron gated |
| Magitronic MGB235 | 2 MB | EEMS | `BUS8` | TBD | docs/real-iron gated |
| PC Tech 4 Megger | 256 K–4 MB | 3.2 | `BUS16_FALLBACK` | TBD | 8-**or**-16-bit capable |
| Quadram QuadEMS+I/O | 1 MB | — | `BUS8` | TBD | docs/real-iron gated |
| Star Gate Quiksand | ≤2 MB | 3.2 | `BUS8` | TBD | speed-graded SKUs |
| Tall Tree JRAM3 | 2 MB | 4.0 | `BUS8` | TBD | docs/real-iron gated |
| **Lo-tech 2MB EMS** (modern) | 2 MB | 3.2 | `BUS8` | `EMIT_CONSECUTIVE` | **in `board.c`; 86Box ✅** |
| **PicoMEM** (modern, EMS mode) | ≥2 MB | 3.2-style | `BUS8` | `EMIT_CONSECUTIVE` | **in `board.c`; host-model** |

"TBD" = the consecutive-register model is the safe first guess, but the register
map needs a per-board source before a descriptor is written.

---

## 4. 16-bit AT catalog — tier-1/2 (out of scope for board-EMS)

These are AT/16-bit boards. They are **not** targets for the tier-0 provider
(286+ gets XMS, §5.4). Kept here as the `BUS16_*` reference set for the
eligibility gate's test cases, and because the two emitter families they exercise
(AST RAMpage, Above Board) are the hard ones already modeled.

| Board | Capacity | Advertised EMS | `slot_compat` |
|---|---|---|---|
| ACER AT M-32 | ≤2 MB | 3.2 | `BUS16_ONLY` |
| **AST Rampage 286** | 2 MB | 4.0 | `BUS16_ONLY` (in `board.c`) |
| AST RampagePlus/286 | 8 MB | 4.0/EEMS | `BUS16_ONLY` |
| Boca BOCARAMAT | 2 MB | — | `BUS16_ONLY` |
| Boca BOCARAMAT Plus | 8 MB | — | `BUS16_ONLY` |
| Computer Elektroniks Mem-AT+ | 3 MB | 3.2 | `BUS16_ONLY` |
| Computer Elektroniks Multi-3AT | 2 MB | 3.2 | `BUS16_ONLY` |
| Computer Elektroniks Multi-4AT | 4 MB | 3.2 | `BUS16_ONLY` |
| Computer Elektroniks RAMFlex | 8 MB | 4.0/EEMS | `BUS16_ONLY` |
| DFI MegaBit | 2 MB | 4.0 | `BUS16_ONLY` |
| DFI MF-3000 | 1.5 MB | — | `BUS16_ONLY` |
| Fivestar AT Aboveboard | ≤3 MB | 4.0 | `BUS16_ONLY` |
| ICS ATMEM300-SP | 3 MB | 3.2 | `BUS16_ONLY` |
| **Intel Above Board Plus** | 8 MB | 4.0 | `BUS16_ONLY` (in `board.c`) |
| **Kingston KTM-16AT (ATaboard!)** | 16 MB | 4.0 | `BUS16_ONLY` (in `board.c`; CHIPS 82C631; **§4.1**) |
| Legacy AT Extended Memory | 3 MB | 4.0 | `BUS16_ONLY` |
| Longshine Ready RAM (AT) | 2 MB | 4.0/EEMS | `BUS16_ONLY` |
| Micron MB-18-DH / 28-DH / 48-DH | 1–4 MB | 4.0 | `BUS16_ONLY` |
| Monolithic JustRAM/AT16 | ≤16 MB | — | `BUS16_ONLY` |
| Monolithic JustRAM/ATZ | 2–8 MB | 4.0 | `BUS16_ONLY` |
| Newer Concentration | 32 MB | 4.0 | `BUS16_ONLY` |
| Newer LIMfile | 8 MB | 4.0 | `BUS16_ONLY` |
| PC Tech 16 Megger | 2–16 MB | 3.2 | `BUS16_ONLY` |
| PC Technologies 286 RAMRacer | 1.5 MB | 4.0/EEMS | `BUS16_ONLY` |
| Quadram Quadboard-AT | 3.5 MB | 4.0 | `BUS16_ONLY` |
| Quadram Liberty-PC | 2 MB | — | `BUS16_ONLY` |
| Star Gate Quiksand (AT) | ≤2 MB | 3.2 | `BUS16_ONLY` |
| Suntek Memoplus-A.4 | 2 MB | 4.0 | `BUS16_ONLY` |
| Tall Tree JRAM AT2 | 2 MB | 4.0 | `BUS16_ONLY` |
| Tall Tree JRAM AT4 | 8 MB | 4.0 | `BUS16_ONLY` |
| Tecmar Captain 286 | 4 MB | 4.0 | `BUS16_ONLY` |
| Veritek Low Profile Megamem | 2 MB | 3.2 | `BUS16_ONLY` |
| Wells American 1MB Module | 1–4 MB | 4.0 | `BUS16_ONLY` |

(The guide's PS/2 MicroChannel and Apple/Amiga/Mac sections are omitted — not ISA, not in any tier's scope.)

### 4.1 Kingston KTM-16AT ("ATaboard!") — the CHIPS 82C631 hardware-EMS reference (RE target)

A 16-bit ISA/AT RAM board for **286 and 386SX** systems, marked `KTM-AT` with a
`KTM-16AT/2` sticker (so sold as the 2 MB SKU; actual capacity = installed SIMMs +
SW2/SW3). Up to **16 MB** across two banks of **30-pin 1Mx9 or 4Mx9 parity SIMMs**
in matched pairs. Up to **two boards** per system. Performance claim: **0 WS reads,
1 WS write**. The photographed unit has all four sockets filled (both banks) with
Hyundai HY514400J-70 DRAM + parity.

**Why it's notable:** the **CHIPS & Technologies P82C631** EMS/memory controller on
the board does the EMS address translation / page-window mapping in *hardware* (a
patent reference names the 82C631 for exactly this). That is how the KTM-16AT
delivers **real LIM EMS 4.0 on a 286** — where you *cannot* fall back on 386 paging
(EMM386-style). It is **multi-mode / split**: conventional **backfill** below 640 K,
linear **EXTENDED** memory ≤ 16 MB, and paged **EMS 4.0** ≤ 16 MB, all selectable.

**Switches (from the manual):**

| Switch | Function |
|---|---|
| SW1-1 | Memory enable. **OFF = enabled**, ON = disabled |
| SW1-2 | Board number. **ON = board #1**, OFF = board #2 |
| SW2 | Bank 1 size (2-pole) |
| SW3 | Bank 2 size (2-pole) |

Per-bank size encoding (the two poles of SW2 / SW3): **No SIMMs** = ON,ON · **2 MB**
= OFF,ON · **8 MB** = OFF,OFF. Bank 1 must be filled before Bank 2; highest-capacity
SIMMs go in sockets P1/P2 first.

**Photo/board markings.** The photographed board is silked `KTM-AT`, stickered
`KTM-16AT/2`, copyright `KTC 1992`, and has a CHIPS `P82C631` controller plus a
Kingston `ATaboard!` ASIC/PAL area. The visible switch tables match the manual:
SW1-1 OFF enables the card, SW1-2 selects board #1/#2, and SW2/SW3 encode bank
size (`ON,ON` = no SIMMs, `OFF,ON` = 2 MB, `OFF,OFF` = 8 MB). The board also has a
visible `NON-EMS` jumper/block, likely related to the linear extended-memory mode
that matters for #79.

**Software — `KTCEMM.SYS`** (Kingston Option Diskette; `KTCSETUP` configures). EMS
mode wants a `CONFIG.SYS` line, e.g. `DEVICE=C:\KTCEMM.SYS FRAME=C800 IOADDR=0208
HANDLES=64`. Banner: *"Kingston Expanded Memory Manager Version 1.00 / Kingston EMS
Add-in Board Installed / N Alternate Register Set(s) Found / 256 EMS Pages Found
(4096KB)…"*. Options:

| Option | Function |
|---|---|
| `HANDLES=hhh` | EMS handles/names, 16–255, default **64** |
| `EXCLUDE=xxxx[-cccc]` / `INCLUDE=…` | exclude / force upper-memory ranges |
| `FRAME=aaaa` | 64 KB EMS page-frame segment |
| `IOADDR=aaaa` | card base I/O address |
| `SCAVENGE=xxxx[-cccc]` | reuse unused shadow-RAM as EMS |

- **Valid IOADDR:** `0208` (default), `0218`, `0258`, `0268`, `02A8`, `02B8`, `02E8`
  — validated directly by `KTCEMM.SYS`. This base list matches several high-offset
  boards, but the driver disassembly rules out the `EMIT_HIGH_OFFSET` protocol for
  the Kingston add-in board.
- **Valid FRAME:** `C000 C400 C800 D000 D400 D800 DC00 E000`; troubleshooting adds
  `CC00 E400 E800 EC00`. Add `FRAME=XXXX` when the driver says *"No Working Memory
  Can Be Found"* (motherboard timing breaks auto-detect).
- **"Alternate Register Set(s) Found"** ⇒ the hardware keeps **more than one page-map
  context** — the basis for EMS 4.0 save/restore-page-map and multitasker (DESQview /
  Windows-286) fast context switching.

**Source (Ardent Tool of Capitalism, Kingston archive, ex-Kingston website):**

| File | Size | Contents |
|---|---|---|
| `KTCEMM.EXE` | 42,851 B | standalone `KTCEMM.SYS` (with a Lotus 1-2-3 2.3 fix) — **the RE target** |
| `16AT.EXE` | 135,514 B | KTM-16AT setup/config files, v1.01 |

The archives have been pulled locally under `artifacts/kingston-ktm16at/`. They are
PKZIP self-extractors, not opaque installers: `KTCEMM.EXE` contains `KTCEMM.SYS` and
`PKUNZIP.EXE`; `16AT.EXE` contains `KTCSETUP.EXE`, `KTCCONF.COM`, the same
`KTCEMM.SYS`, and `PKUNZIP.EXE`. Extracted driver SHA-256:
`e2cb0c294cd92ca3c94e23ccf814bd9887852701ffeaed5b7bfe9c0b7a30db0b`.

**Reverse-engineering status.** `KTCEMM.SYS` is a DOS character device named
`EMMXXXX0`, carrying CHIPS & Technologies strings (`V 1.20`, copyright 1989-91,
`Chips and Technologies Neat System`, `Chips 250 System`, `LeAP System`) plus
Kingston-specific strings (`82C631 EMS Mapper Installed`, `Kingston EMS Add-in
Board Installed`, `Alternate register set(s) found`). It has two hardware paths:

- **Native C&T chipset path:** uses the standard C&T indexed register pair
  `OUT 22h,index` / `IN|OUT 23h,data` and family-specific internal register tables.
  This path configures chipset EMS/shadow/UMB decode and mapper enable bits.
- **Kingston add-in board path:** uses the selected `IOADDR` base block. This is the
  path relevant to `board_kingston_ktm16at` and it is not `EMIT_HIGH_OFFSET`.

The add-in-board map primitive at `KTCEMM.SYS` offset `1744h` is:

```asm
out base+2, logical_map_register & 3fh
out base+3, physical_page_low
out base+4, physical_page_high_control
```

The inferred Kingston/C&T base-port block is:

| Port | Meaning |
|---|---|
| `base+0` | status / current register set, low 3 bits |
| `base+1` | alternate register-set select |
| `base+2` | logical map-register select (`0..3Fh`) |
| `base+3` | physical page low byte |
| `base+4` | physical page high/control bits (`page` readback masked to `03FFh`) |
| `base+5` | board control/enable bits |

The driver's register-test path round-trips `55h` and `AAh` through `base+3` after
selecting each logical map register through `base+2` and control state through
`base+4`. `KTCCONF.COM` is separate configuration plumbing: it parses two
4-hex-digit arguments and serializes them to ports `D200h` and `D202h`, not the EMS
hot map path.

**RE gates — CLOSED** (resolved from the disassembly, now in `board.c`/`board_detect.c`):

- **Window numbering:** the map primitive (`@0x1744`) takes a *direct* logical register
  (`AL & 0x3F`); for the 64 KB 4-window frame the windows are logical registers `0..3`
  (identity). The emitter writes `window` to `base+2` as the selector.
- **Unmap/disable value:** physical page **`0x3FF`** — confirmed at `@0x1759`, where a map
  of `0x3FF` is kept verbatim in add-in-board mode. Unmap = select window, write
  `base+3 ← 0xFF`, `base+4 ← 0x03` (`synth_kingston_unmap`).
- **Probe:** modelled on the driver's register test (`@0x62f6`) — enable the mapper
  (`base+5 |= 0xC0`, `@0x1602`), select register 0, round-trip `0x55`/`0xAA` through
  `base+3` under a control value at `base+4`, verify both readbacks; leave the register
  unmapped (`bd_probe_kingston`). At INIT nothing is mapped, so leaving register 0
  unmapped is non-destructive.
- **`base+5` control:** the mapper must be enabled (`base+5 |= 0xC0`) before it responds,
  so the probe enables it first.

The high-byte register stores `(page>>8) & 0x83` (`@0x1773`) — bit 7 is a control bit
passed through (0 for valid `0..1023` pages). max_page `1023` is confirmed by the
`0x3FF` page mask. Open *follow-ups* (not gates): the EMS-4.0 `>4`-window large-frame
banking (the board exposes 64 logical registers), and the default `frame_seg`.

**Relevance to XMMx86 — three angles:**
1. **#78 / §5.4 (EMS on 286+):** a *hardware* EMS 4.0 board, not a 386 emulator. Once
   the 82C631 model is RE'd it is a genuine new emitter family (the C&T controller
   used across many period boards) and the reference for the "hardware/emulated EMS
   on 286" path. It is `BUS16_ONLY`, so out of scope for the tier-0 8-bit provider —
   its EMS relevance is the 286/386 (tier-1/2) context.
2. **#79 RAM-board caching:** in **EXTENDED (linear) mode** it is precisely the
   *extended-configurable linear* board class (§1, `ISA_BOARD_MEMORY.md`) that the
   slow-XMS-extent feature wants — **the class 86Box's bank-switched `isamem` cards
   cannot emulate.** Importantly, in linear mode it needs **no descriptor**:
   `cache_probe_extent` finds it generically by walking linear RAM above the
   motherboard top. So a real KTM-16AT in extended mode is a strong candidate for the
   first *real* (non-synthetic) #79 board-found validation.
3. **RE platform:** switch-configured, a known controller family, and an ISA aperture
   whose page-window behavior is bus-observable.

**Repository status:** `board_kingston_ktm16at` (`board.c`) uses the **`EMIT_KINGSTON_C631`**
family — `bd_synthesize_map` + `synth_kingston_unmap` + `bd_probe_kingston`, all
host-tested (`test_ems_board.c`, `test_board_detect.c`). It is **now wired into the
`bd_detect` table**; being `BUS16_ONLY`, the slot gate recognizes it on 286+ and skips
it on a tier-0 8-bit slot. The high-offset hypothesis is rejected. Not live-validated
(no 86Box model / no hardware) — golden-vector/host-model only; the §6 follow-up is the
EMS-4.0 large-frame banking and a real-hardware cross-check.

---

## 5. Design notes

### 5.1 Why "report 4.0, back the detection-safe subset"

The XT catalog (§3) shows nearly every board advertising **EMS 4.0** on an 8-bit
bus with a 4-window frame. That is the period norm, not an edge case. A 4-window
board cannot honor 4.0's map-anywhere functions, so #78:

- reports version `0x40` and implements the **detection-safe** surface
  (58h mappable-array, 50h map-multiple, 4Eh page-map, plus 53h/54h names and
  57h move/exchange);
- leaves the map-anywhere extras (4Fh/51h/55h/56h/59h/5Ah–5Dh) at status `84h`,
  which a conformant 4.0 client tolerates because it sizes itself from the 58h
  mappable-physical-array.

This catalog is the empirical justification for that call. (Full rationale in
[`EMS_DESIGN.md`](EMS_DESIGN.md) §3a.)

### 5.2 Emitter-family coverage

The whole catalog reduces to three emitter families (§1.4). The simple XT boards
(§3) are consecutive-register; the AT segment (§4) is dominated by AST RAMpage
and Above Board and their clones — exactly the two complex families already in
`board.c`. So board *recognition* is mostly probe + descriptor work, not new
emitter work.

### 5.3 Validation availability — the honest picture

86Box emulates more EMS cards than first assumed — `lotechems`, `iab`, and
`rampage` are all register-accurate enough for live bank-switch validation
(`BOARD_VALIDATION.md`), and the **Micro Mainframe EMS-5150T** is emulated too.
That makes the practical pre-hardware validation set:

- **86Box, end-to-end:** Lo-tech 2MB (✅), Intel Above Board (✅), and the
  EMS-5150T (target for #78). AST RAMpage is blocked by an emulator-variant gap,
  not a code defect.
- **host-model only:** PicoMEM, Above Board Plus 8, and every "TBD" board —
  logic is testable behind the I/O seam against our register model, but the model
  itself is confirmable only on the emulated/real card.
- **real-iron only:** the non-emulated period boards (AST Rampage/2, JRAM3,
  Fivestar, …), gated additionally on obtaining register-level documentation.

### 5.4 Scope: tier-0 board-EMS vs. a future "emulated EMS on 286+"

This catalog drives **tier-0 board-EMS only**. Period software that speaks *only*
INT 67h still needs EMS on a 286/386 — but the period-correct answer there is EMS
**emulated out of extended memory** via the MMU/LOADALL (the EMM386/EMM286
approach), a *different mechanism* than bank-switching a hardware board.
Architecturally that would reuse the host-tested `ems_core` manager + `ems_dispatch`
INT 67h surface with a **different backend** (extended-memory-backed instead of
board-backed) over the existing `g_xfer`/LOADALL/unreal substrate. It is a
distinct, not-yet-filed task; the §4 table is its market context, not its parts
list.

---

## 6. Action items this catalog feeds (#78)

1. Add a **Micro Mainframe EMS-5150T** descriptor + probe — register map pulled ([`86BOX_EMS_CARDS.md`](86BOX_EMS_CARDS.md)), descriptor ready; the one tier-0 board we can validate end-to-end in emulation.
2. Add `slot_compat` to `board_descriptor_t`; tag §2–§4 boards (the gate's test matrix).
3. Board probe functions against the `io_read/write_byte` seam → host-tested present/absent/wrong (the `ck286.c` `*_probe()` pattern).
4. `bd_detect()` table walk + the `slot_compat` gate.
5. **Finish the Kingston KTM-16AT / CHIPS 82C631 descriptor (§4.1):** `KTCEMM.SYS` has been pulled and the hot map path is partly RE'd: reject high-offset, implement a dedicated Kingston/82C631 base-port emitter (`base+2` index, `base+3/+4` page data), then confirm window numbering, unmap semantics, and a save/restore-safe probe before adding it to `bd_detect`. Separately, validate its **linear EXTENDED mode** as a real #79 RAM-board-caching extent (no descriptor needed — `cache_probe_extent` finds it).
