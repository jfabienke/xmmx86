# Adding a board to the driver — the mechanical checklist

_Last updated: 2026-07-02 15:05 CEST · Status: REFERENCE_

The RE record (register map, probe, gates) goes in [`re/<board>.md`](re/README.md);
this file is the **codebase** side — exactly what a new board adds to the driver, and
where. Grounded in a full touch-point audit of `board.c` / `board.h` / `board_detect.c`
/ `tools/mkfrag.py` / `frag/`. The methodology (how to RE the board first) is
COMPACTION_HANDOFF §7.

## The one invariant

Board support is **descriptor-driven**: it links only into the EMS/CACHE blobs and the
host clients, never the tier engines. So **the default build stays byte-identical
(21400 B / sha `a69c3c98d5f5b2b0`)** after any board addition. If the default sha moves,
something leaked into the engine — stop and find it. (EMS/CACHE blob sizes *do* move;
re-record them in COMPACTION_HANDOFF §6.1a.)

## A. Always (board fits an existing emitter family) — ~7 files

1. **`board.c`** — one `const board_descriptor_t board_X = { … }` (existing instances ~:33–162). The 14 fields:
   `name`, `emitter` (family), `io_base`, `frame_seg` (0 for absolute-window AST),
   `window_count`, `max_page`, `page_bias`, `attr_byte`, `unmap_value`, `commit`
   (`COMMIT_NONE/ENABLE_ONCE/PER_MAP`), `commit_port`, `readable`, `bus_width`, `slot_compat`
   (`BUS8/BUS16_FALLBACK/BUS16_ONLY`).
2. **`board.h`** — `extern const board_descriptor_t board_X;` (~:61–79).
3. **`board_detect.c`** — add `&board_X` to `table[]` (~:202–211, most-likely-first, NULL-terminated).
   *If the probe protocol is novel* (not readable-round-trip or Kingston-style): add a
   `static int bd_probe_X()` + a dispatch line in `bd_probe` (~:96), and cover it in
   `window0_port` (~:36–42) and `bd_count_pages` (~:128–190) if page-sizeable.
4. **`test_frag_parity.c`** — golden `g_X_map[]` (and `g_X_unmap[]` unless the family declines unmap
   like AST), captured at **window 1, page 63** (~:30–42); add the two `gold_*` calls (~:72–86) and a
   `bds[]` slot in the repatch loop (~:98–102).
5. **`test_ems_board.c`** — an install+map block (`ems_board_install` + `ems_alloc`/`ems_map_page`) plus
   `check_emits` / fast-path checks; a **multi-OUT** family also needs an exact-bytes test on the
   `test_kingston_emitter` template (~:109–151).
6. **`test_board_detect.c`** — slot-eligibility, `bd_probe`/`bd_detect` present/absent/wrong-base, and
   `bd_count_pages` cases; *if the probe is novel*, add a `cksim_X_install` simulator in `ck_io.c` +
   `ck_hal.h`.
7. **`boardmap.c`** — one `else if (!strcmp(which,"X")) bd = &board_X;` (~:148–151). All four modes
   (default / `count` / `dump` / `frags`) then work through the generic path.
   Plus a `box_<board>.cfg` if 86Box emulates the card.

## B. Additionally, only if the board needs a NEW emitter family — ~5 more files

8. **`frag/<fam>.asm`** — NASM template (`bits 16`, `org 0`, IF-preserving `pushf/cli/…/popf`), with
   a **sentinel immediate per slot** from the pools (imm16 `0xE3A7…`, imm8 `0xD1…`); the scanner
   fails the build unless each sentinel occurs exactly once.
9. **`tools/mkfrag.py`** — a `FRAGS` entry (~:44–53, shape→ordered slot decls) and one/more `ROLES`
   entries (~:57–68, role→shape + one `VID_*` per slot).
10. **`board.h`** — new `EMIT_*` enum constant (~:16–25). *(`EMIT_INDEX_DATA` is already declared.)*
11. **`board.c`** — new `VID_*` constants (~:17–25, before `#include "build/board_frags.h"`) + a
    `case VID_…:` in `frag_synthesize` (~:186–208) computing each slot value from `(bd, window, page)`.
12. **`board.c` dispatch** — add the `EMIT_*` case to `bd_synthesize_map` (~:230–243),
    `bd_synthesize_unmap` (~:342–354), `bd_page_repatch` (~:310–329), `bd_window_for_seg` (~:385–399),
    and decide whether `bd_map_io`/`bd_unmap_io` (~:262–274/:368–380) accept the primitive (single-OUT)
    or decline it (multi-OUT → falls back to `bd_synthesize_map`).

`build/board_frags.h` regenerates itself from all three entrypoints (`build_loadhigh.sh`,
`host_test.sh`, `Makefile`). Keep the `VID_*` enum ↔ mkfrag `ROLES` in sync.

## Never touched per-board (fully abstract over `board_descriptor_t*`)

`ems_board.c`, `ems_provider.c`, `jit.c`, `mm_adapt_board.c` — they consume the descriptor generically.

## Verify

`./host_test.sh` all suites "0 failed"; `./build_loadhigh.sh` → default 21400 B / `a69c3c98d5f5b2b0`;
`boardmap <board> frags` hex == host goldens; for an emulated card, EMS smoke on the matching 86Box
profile (`[POST80]` frame + pool + `EB AA EC 55` read-back). Then fill `docs/re/<board>.md`, add the
`EMS_BOARD_CATALOG.md` status row, **add a row to [`CAPABILITY_MATRIX.md`](CAPABILITY_MATRIX.md)**
(vendor × capability, with the validation tier), and commit.
