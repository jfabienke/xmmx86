# AST RAMpage/XT — Hardware Register Interface (modeled from 86Box `isamem.c`)

_Last updated: 2026-07-02 17:47 CEST · Status: VALIDATED (86Box `rampage`, glabios 8088) — closes the AST 86Box gap_

## 0. One-paragraph summary

8-bit ISA EMS card. **The key fact:** 86Box's always-compiled `rampage` card emulates the AST
RAMpage/**XT** as a **plain `EMIT_HIGH_OFFSET`** EMS card — NOT the absolute-window EEMS register
file of the real AST RAMpage **286** (which XMMx86 models separately as `board_ast_rampage286`,
`EMIT_AST_RAMPAGE`, golden-vector only / `86Box ⚠️`). So `board_ast_rampagext` is the **validatable
AST board**: it runs on the emulated card and closes the standing "AST 86Box ⚠️" gap.

## 1. Provenance & legality

- **Model source:** 86Box `isamem.c` (`ISAMEM_RAMPAGEXT_CARD`, `#ifdef USE_ISAMEM_RAMPAGE` — enabled
  in our 86Box build). Register-accurate emulator model.
- **Legal basis:** interoperability against an open-source emulator model.

## 2. Register model  **[CONFIRMED — isamem.c]**

| Field | Value |
|---|---|
| decode | high-offset: window W reg at `base \| (W<<14)` (@842, non-Lotech path) |
| page reg | `val & 0x7F` = page, `val & 0x80` = enable (`ems_out`) |
| max_page | 127 (7-bit page field) |
| unmap | write bit7 clear (0x00) |
| base | default **0x218**, options {208,218,258,268,2A8,2B8,2E8} |
| frame | **HARDCODED E000** (`dev->frame_addr[0] = 0xe0000` @isamem:587 — no config option) |
| conventional | a `start` (backfill) switch — set **0** for EMS-only (see §4) |
| bus | 8-bit ISA (`DEVICE_ISA`) → `BUS8` |

The EMS map primitive is the standard high-offset OUT; the `rampage` map golden reuses the
high-offset template at base 0x218 (`test_frag_parity.c`).

## 3. Why this is a SEPARATE board from `board_ast_rampage286`

The real AST RAMpage 286 uses an EEMS map-anywhere register file (window-bank + page-reg + commit,
absolute UMA windows) — that is `EMIT_AST_RAMPAGE` (`board_ast_rampage286`), golden-vector verified
but **not** runnable on any 86Box card (the emulator models only the XT variant). 86Box's `rampage`
is a DIFFERENT, simpler device: a plain high-offset EMS card. Modeling it as
`board_ast_rampagext` (`EMIT_HIGH_OFFSET`) gives an AST board that IS emulator-validatable.

## 4. Config gotcha — conventional backfill  **[CONFIRMED — isamem.c @651-661]**

Unlike a pure EMS card, `rampage` has a "Memory Start Address" (`start`) switch that backfills
CONVENTIONAL memory: `if (start_addr > 0) { ... extend conventional up to 640K ... }`. On the
8088/640K glabios profile, `start=640` + a multi-MB size maps card RAM OVER the F000 BIOS ROM and
**bricks the machine** (`basemem=0KB`, `biosROM=FF`, `CS=FFFF`). The comment at :647 is explicit:
"No memory is added if it is set to 0." So for an EMS-only test, set **`start = 0`** — all memory
goes to the EMS pool, no conventional backfill, no ROM collision.

## 5. Validation — 86Box `rampage`, glabios 8088 (2026-07-02)

`box_rampagext.cfg` (isamem `rampage`, base 0218, size 2048, **start 0**), EMS auto-detect smoke:
```
E1 80  (128 pages)   E3 40  (EMS 4.0)   E5 E0  (fn 41h frame = E000)
DD E0  (frame E000)  E6 80  (128-page pool)   EB AA  EC 55  (bank-switch read-back OK)
```
Auto-detect selected AST RAMpage/XT at **0x218 / E000** (unique base, round-trip probed — unlike
the absolute-window board_ast_rampage286 which isn't), `bd_count_pages` read 128 pages, map/read-back
round-trip passed. **This closes the "AST 86Box ⚠️" gap** with a validatable AST board. Boot needs
~60s emulated.

## 6. RE gates — CLOSED vs open

**Closed:** high-offset decode + base + fixed E000 frame, the `start=0` EMS-only config, end-to-end
86Box validation. **Open:** the conventional-backfill (`start>0`) path + the dual-paging TODO noted
in isamem's own comments (not needed for the EMS provider).

## 7. Codebase footprint

`board.c` (`board_ast_rampagext`), `board.h` (extern), `board_detect.c` (table entry, before
`board_ast_rampage286`), `test_frag_parity.c` (rampagext goldens), `test_board_detect.c`
(probe/detect/count), `boardmap.c` (`rampagext`), `box_rampagext.cfg`. Default build byte-identical
(21400 B / 1db1a8fad48b3c9f).
