# XMMx86 Capability Matrix — vendor/model × what the driver handles

_Last updated: 2026-07-02 22:20 CEST · Status: MAINTAINED (update on every board add)_

The single consolidated view of **which boards XMMx86 drives and how**. Rows are
vendor/models; columns are the driver's capabilities for each. Derived from the
`board.c` descriptors + the per-board RE records in [`re/`](re/README.md) + the
86Box validation runs. For the period buyer's-guide survey of ~45 candidate
boards (mostly un-modeled), see [`EMS_BOARD_CATALOG.md`](EMS_BOARD_CATALOG.md);
for how to add a board, [`ADD_A_BOARD.md`](ADD_A_BOARD.md).

## Legend

- **Emitter** — the bank-switch primitive family (`board.h` `emitter_family_t`).
- **Tier** — 0 = 8088/8086 (board-EMS provider); 1/2 = 286/386+ (board can back XMS, §Phase 4).
- **Frame** — `fixed@SEG` hardwired · `prog` programmed at INIT (`bd_program_frame`) · `absolute` map-anywhere (no fixed frame).
- **Detect** — how auto-detection recognizes it: `round-trip` (readable page reg) · `+frame` (frame-backing disambiguation) · `kingston` (dedicated 3-port probe) · `n/a` (not auto-probed).
- **Validation** — `86Box ✅` end-to-end on an emulated card · `host` host-model/golden-vector only · `86Box ⚠️` emulator models a different variant.

## Boards modeled in `board.c`

| Vendor / Model | Emitter | Bus / Tier | EMS | Frame | Win / max-pg | Detect | Validation |
|---|---|---|---|---|---|---|---|
| Micro Mainframe **EMS-5150T** | `HIGH_OFFSET` | 8 / t0 | 4.0¹ | `fixed@D000` | 4 / 127 | round-trip +frame | **86Box `ems5150` ✅** |
| Everex **Maxi Magic EV-165A** | `HIGH_OFFSET` | 8 / t0 | 4.0¹ | `fixed@E000` | 4 / 127 | round-trip +frame | **86Box `ev165a` ✅** |
| Everex **EV-159 RAM 3000** | `HIGH_OFFSET` +`prog_frame` | 8/16 / t0 | 4.0¹ | **`prog`** (→D000) | 4 / 127² | round-trip +frame | **86Box `ev159` ✅** (single-frame) |
| Lo-tech **2MB EMS** | `CONSECUTIVE` | 8 / t0 | 3.2 | `fixed@E000` | 4 / 127 | write-only³ | **86Box `lotechems` ✅** + BSD source |
| **PicoMEM** (EMS mode) | `CONSECUTIVE` | 8 / t0 | 3.2 | `fixed@E000` | 4 / 255 | round-trip +frame | host |
| Intel **Above Board Plus** | `HIGH_OFFSET` | 16 / t1-2 | 4.0 | `fixed@C000` | 4 / 127 | round-trip +frame | **86Box `iab` ✅** |
| Intel **Above Board Plus 8** | `HIGH_OFFSET` | 8 / t0 | 4.0 | `fixed@C000` | 4 / 127 | round-trip +frame | host (8-bit twin) |
| AST **RAMpage 286** | `AST_RAMPAGE` | 16 / t1-2 | 4.0 | `absolute` | 64 / 511 | n/a⁴ | host (golden); **86Box `rampage` ⚠️** (XT variant) |
| Kingston **KTM-16AT** (82C631) | `KINGSTON_C631` | 16 / t1-2 | 4.0 | `fixed@E000` | 4 / 1023 | kingston | host (RE'd from KTCEMM.SYS) |
| C&T **82C631 chipset EMS** (NEAT) | `chipset_enable`⁵ + `KINGSTON_C631` | 16 / t1-2 | 4.0 | **`prog`**⁵ (→D000) | 4 / 1023 | chipset⁵ | host (RE'd from KTCEMM.SYS; no 82C631 emulator) |
| AST **RAMpage/XT** (86Box model) | `HIGH_OFFSET` | 8 / t0 | 4.0 | `fixed@E000` | 4 / 127 | round-trip +frame | **86Box `rampage` ✅** (closes the AST gap⁶) |
| Boca **BocaRAM/XT** | `HIGH_OFFSET` | 8 / t0 | 4.0 | `fixed@D000` | 4 / 127 | round-trip +frame | **86Box `brxt` ✅** (was mis-doc'd consecutive⁷) |
| Boca **BocaRAM/AT** | `HIGH_OFFSET` | 16 / t0 | 4.0 | `fixed@D000` | 4 / 127 | round-trip +frame | host-golden — map ≡ `brxt`; 16-bit AT sibling, `bocaat`-selected, 286 e2e pending |
| Headland **HT12/HT18 chipset EMS** | **`INDEX_DATA`**⁸ | 8/16 / t0-2 | 4.0 | `fixed@D000` | 4 / 63 | headland⁸ | **86Box `quadt286` ✅** (map primitive proven⁸) |

¹ Advertises 4.0; the level auto-drops to lean 3.2 on a board with <1 MB populated (LTEMM-style reclaim), and `/EMS32` forces it. ² 7-bit page reg caps one frame at 128 pages / 2 MB; the board's 3 MB needs its 2nd bank (open follow-up). `bd_count_pages` measures actual installed pages. ³ Lo-tech's registers don't read back → not round-trip-probed; a memory-based probe is a follow-up. ⁴ AST's map-anywhere family isn't round-trip-probed; golden-vector verification stands, live cross-check needs real 286 hardware. ⁶ 86Box models the AST RAMpage **XT** as a plain high-offset card (not the absolute-window EEMS of `board_ast_rampage286`) — this is the validatable AST board. ⁷ `isamem.c` gates the consecutive handler solely on Lo-tech; BocaRAM/XT is high-offset. ⁵ **Motherboard-chipset EMS**, not an add-in board: the 0x22/0x23 config registers DETECT (reg 0x6D writable), PROGRAM (reg 0x6D frame+base nibbles), and ENABLE (reg 0xB0) the on-chipset 82C631 mapper at INIT (`bd_chipset_enable`); once enabled it presents a Kingston-compatible I/O window, so the runtime map reuses `EMIT_KINGSTON_C631`. RE'd from KTCEMM.SYS's native chipset path; `EMIT_INDEX_DATA` is not this board's map path (the index/data is a config protocol for the 82C631, not a page-map primitive — the family's true user is the Headland chipset EMS, footnote 8). See [`re/ct-neat-82c631.md`](re/ct-neat-82c631.md).

⁸ **Motherboard-chipset EMS** (Headland HT12/HT18 / GC10x), the map primitive the `EMIT_INDEX_DATA` family was declared for: `OUT 0x1EE,slot` selects a page register (MAR), `OUT 0x1EC,mr` writes the map-register word (bit9 = per-page enable). Enabled once at INIT through the CRI: `OUT 0x1ED,0` selects cr0, `OUT 0x1EF,0x02` sets its global-EMS bit. Auto-detected by `bd_probe_headland` (CRI enable → map window-0 slot → frame round-trip; disjoint 0x1EC–0x1EF ports so it never false-matches). RE'd from 86Box `headland.c` + HT12MM.SYS; the map primitive is **proven on emulated silicon** — the shipping emitter maps a page on `quadt286` ([`re/headland-ht12.md`](re/headland-ht12.md) §8). Full resident-driver e2e awaits a keyboard-injectable HT18 machine (the AMI Setup-menu wall blocks the HT18 profiles headless).

## RE campaign — COMPLETE

_All planned boards landed; nothing is in flight or queued._ Phase 4 (BocaRAM/XT + AST RAMpage/XT)
shipped and **both validated end-to-end on 86Box** — BocaRAM/XT resolved a consecutive-vs-high-offset
doc discrepancy; AST RAMpage/XT closed the standing AST `86Box ⚠️` gap. Phase 3 (C&T 82C631 chipset
EMS) shipped as a chipset-enable capability — RE overturned the *82C631*-`EMIT_INDEX_DATA` premise (it
is a config protocol on the C&T part, not a map primitive). The **`EMIT_INDEX_DATA` family then found
its true user**: the Headland HT12/HT18 chipset EMS (0x1EC–0x1EF MAR/map-register), RE'd from 86Box
`headland.c` + HT12MM.SYS and with its **map primitive proven on emulated silicon** (`quadt286`) — a
full emitter family + auto-detection (`bd_probe_headland`), byte-identical default build preserved.

Coverage now: **13 boards across 6 emitter descriptors, 7 validated end-to-end on 86Box** (ems5150,
ev165a, ev159, lotechems, iab, rampage, brxt; BocaRAM/AT is host-golden, map ≡ brxt) + the Headland `INDEX_DATA` map primitive proven on
`quadt286` (full driver e2e HT18-machine-gated). Remaining structural gap: a real LINEAR RAM board for
#79 caching (no emulated linear board exists — real-iron only).

## Cross-cutting capabilities (apply across boards, not per-model)

| Capability | What it does | Scope | Validation |
|---|---|---|---|
| **EMS provider** (tier-0) | LIM EMS 4.0 subset over any modeled bank-switched board on an 8088/8086 | any t0 board | 86Box ✅ (ems5150/ev165a/ev159) |
| **Board-backed XMS** (Phase 4) | Serve XMS handles out of a bank-switched EMS board; fast-first spill; Lock-migrate | any bank-switched board on 286+ | 86Box ✅ (ems5150 rigs) |
| **Load-high board-UMA pin** (#73) | Pin board pages into the frame windows as writable UMA and relocate the engine HIGH (416 B conventional) | tier-1/2 CACHE build | 86Box ✅ (ems5150) |
| **`/EMSHIGH`** (tier-0) | Pin the top board page into window 3 and relocate the whole EMS driver into it (464 B conventional) | tier-0 EMS build | 86Box ✅ (ems5150) |
| **`/EMS32`** | Force lean EMS 3.2 residency (reclaim the 4.0 tail) | any t0 EMS board | 86Box ✅ |
| **Frame-aware detection** | Disambiguate same-base boards by which frame their RAM backs | all round-trip boards | 86Box ✅ (ev165a vs Above Board) |
| **Programmable frame** | Set a board's frame location at INIT (`bd_program_frame`) | `prog_frame` boards (EV-159) | 86Box ✅ (D000→DC00 movement) |
| **Chipset-EMS enablement** | Detect + program + enable an on-motherboard C&T 82C631 EMS mapper via the 0x22/0x23 config registers (`bd_chipset_enable`), then serve EMS through its window | `chipset_enable` boards (C&T NEAT) | host (RE'd from KTCEMM.SYS; no 82C631 emulator) |

## Maintenance

Update this file whenever a board is added (per `ADD_A_BOARD.md`) or a validation tier
changes. The board rows mirror the `board.c` descriptors + `board_detect.c` table; the
Validation column reflects the last 86Box run (record the postcard evidence in the board's
`re/<board>.md` §8). Keep the emitter/frame/detect columns in sync with the descriptor.
