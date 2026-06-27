# ISA EMS RAM-board catalog — period hardware reference

_Status: **REFERENCE.** A catalog of the ISA expanded-memory boards XMMx86's
board layer targets, classified for the tier-0 EMS provider (#78) board-
recognition work. Last updated: 2026-06-27 16:12 CEST._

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
| **Micro Mainframe EMS-5150T** | 2 MB | 3.2 | `BUS8` | **`EMIT_HIGH_OFFSET`** | **86Box-emulated — the #78 validation target.** Register map pulled ([`86BOX_EMS_CARDS.md`](86BOX_EMS_CARDS.md)): high-offset, base {208,20A,20C,20E}, **fixed D000 frame**. Descriptor ready. |
| AST Rampage/2 | 2 MB | 4.0 | `BUS8` | likely `EMIT_AST_RAMPAGE` | docs/real-iron gated |
| ATD 1083 | 2 MB | 4.0 | `BUS8` | `EMIT_CONSECUTIVE` (TBD) | docs/real-iron gated |
| Boca BOCARAMXT | 2 MB | — | `BUS8` | TBD | docs/real-iron gated |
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
