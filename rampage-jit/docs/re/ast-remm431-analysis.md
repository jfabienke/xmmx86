# REMM.SYS v4.31 — Reverse-Engineering Analysis

**Target:** `REMM431.SYS` (AST Research Expanded Memory Manager)
**Internal version string:** `Expanded Memory Manager Version 4.31` / `AST Research Version 04.30.00` / `Copyright 1988 AST Research Incorporated`
**Size:** 17,009 bytes · **MD5:** `83864b8dba18699a89cd7f5941cc7a76`
**Source:** archive.org `REMM431_ZIP` (latest obtainable standalone; v4.70 exists on pcorner.com but that host is unreachable)
**Format:** 16-bit real-mode x86 MS-DOS character device driver, device name `EMMXXXX0`
**Tooling:** radare2 6.0.8 (`-a x86 -b 16`)
**Analysis date/time:** 2026-06-18 12:29:00 CEST

---

## 1. Executive summary

REMM.SYS is a complete **LIM/EMS 4.0** Expanded Memory Manager for AST RAMpage-family boards. It is a single DOS character device driver whose **device interface does almost nothing** (it exists so `CONFIG.SYS` can load it and run `INIT`); all real work happens behind **`INT 67h`**, the EMS software interrupt. It implements the full standard EMS function set 40h–5Dh, a 3.x compatibility pair (49h/4Ah), and a private AST extension range **60h–6Bh** used by sibling utilities (REX.SYS, fASTdisk, SuperSpool) to negotiate with the board.

82 routines were recovered and named. The architecture is a clean three-layer design:

```
  INT 67h / device entry  →  per-function EMS handlers  →  shared primitives  →  board I/O leaves
```

---

## 2. Binary / memory map (offsets within the driver's load segment)

| Range | Contents |
|-------|----------|
| `0x0000–0x0011` | DOS device-driver header (`FFFFFFFF`, attr `0x8000`, strategy `0x300`, interrupt `0x30B`, name `EMMXXXX0`) |
| `0x0012–~0x011F` | Sign-on banner + working variables (CS-relative globals, see §3) |
| `0x02E2–0x0301` | Saved SS/SP + **device-command dispatch table** (14 words) |
| `0x0300 / 0x030B` | Strategy / device-interrupt (command) routines |
| `0x0366–0x03A1` | **EMS standard function table** (funcs 40h–5Dh; index = func−40h) |
| `0x03A2` | **`INT 67h` handler entry** (installed by INIT via `AH=25h`) |
| `0x03ED–~0x1850` | EMS function handlers + shared primitives + board I/O |
| `0x18E9` | **AST private-function table** (funcs 60h–6Bh) |
| `0x1BF0–0x1C2C` | Detection state: `GACDXXX0` sig, 7-port probe table, chained-EMM vector, board port |
| `0x1DDA–~0x21BA` | Message/error string pool (`$`-terminated) |
| `0x21BB–~0x2520` | **INIT** routine + command-line parser + memory sizing |
| `0x3FF5–0x4271` | Console/BIOS helper leaves (INT 21h, INT 15h) |

**Detection I/O ports** probed for an AST board: `0x208, 0x218, 0x258, 0x268, 0x2A8, 0x2B8, 0x2E8`.

---

## 3. Global data structures (CS-relative)

| Addr | Meaning |
|------|---------|
| `[0x90]` | Handle table base pointer |
| `[0x92]` | Max handle count (default 255) |
| `[0x98]` | Free physical-page count |
| `[0x9a]` | State-image segment (warm-boot persistence) |
| `[0x9c]` | Page-allocation **bitmap** base |
| `[0x9e]` | Page-map save-area base |
| `[0xb0]` | Bytes per saved-window stride |
| `[0xb3]` | Sticky hardware/handle error latch (returned as EMS status) |
| `[0xbe]` | Physical (mappable) page descriptor table base |
| `[0xc2]/[0xc4]` | Saved previous `INT 67h` vector |
| `[0xc6]/[0xc8]` | Device request-packet pointer (written by Strategy) |
| `0x157A` | **Window descriptor table** — 14 bytes/entry, count `[0x15ea]`; `[+0xc]&0x20` = window-type bit; port at `[+0]` |
| `[0x15ec]/[0x15ed]` | Board mode / register-select bytes; page-frame in `[0x15ec]&0xC0` |
| `[0x1bf8]/[0x1bfa]` | Chained EMM far entry (if another EMM/board owns the window) |
| `[0x1bfc]` | Detected board control I/O port |
| `[0x1c2c]` | Bypass flag (set when running under another memory manager) |

**Handle-table entry = 14 (0x0E) bytes:** `+2` = allocated page count, `+5` = flags (bit 1 = in use).

---

## 4. Dispatch flow

**Strategy (`0x300`):** saves request-packet `ES:BX` → `[0xC6]/[0xC8]`, `retf`.

**Device interrupt (`0x30B`):** switches to a local stack, reads command byte (`req+2`), bounds-checks ≤ 13, dispatches via table at `0x2E6`. Only **command 0 (INIT)** does work; all others return success stubs. Unknown command → status `0x8103`.

**`INT 67h` handler (`0x3A2`):**
1. Check sticky error latch `[0xB3]`; if set, return it.
2. `ast_ext_validate` first — if the function is in AST's private 60h–6Bh range, handle it and return.
3. Else `sub bl,0x40; cmp bl,0x1E; ja err` (range 40h–5Eh) → `call word [bx*2 + 0x366]`.
4. Latch hardware/handle errors (AH=80h/81h) into `[0xB3]`; return status in caller's AH.

---

## 5. Annotated call graph — **leaves-up**

Tiers are ordered bottom (primitives that call nothing internal) to top (entry points). `→` lists internal callees.

### Tier 0 — Leaves (primitives; hardware / BIOS / DOS)

| Addr | Name | Design intent |
|------|------|---------------|
| `0x4000` | `leaf_con_putc` | Output one char via DOS `INT 21h/AH=02h`. |
| `0x1cb7` | `leaf_board_commit` | Commit a mapping change: if a chained EMM is present, far-call `[0x1bf8]`; else `OUT` enable byte `1` to board port `[0x1bfc]`. No-op if bypass flag `[0x1c2c]` set. |
| `0x146c` | `leaf_handle_lookup` | **The central utility (17 callers).** Validate handle in `DX` vs `[0x92]`; compute entry `DI = [0x90] + DX*14`; test in-use flag `[DI+5]&2`. Returns entry ptr + ZF. |
| `0x1424` | `leaf_bitmap_ptrmask` | For page index `BX`, compute byte ptr (`base + BX>>3`) and bit mask (`1 << (BX&7)`) into a page bitmap. |
| `0x4233` | `leaf_bios_machine` | Identify machine model/submodel via `INT 15h/AH=C0h` (PS/2 vs AT, model bytes F8h/FCh). |
| `0x2503` | `leaf_memtest_cell` | Non-destructive RAM test: write `AL` and `~AL` to `ES:SI`/`ES:DI`, read back & compare. |
| `0x2425` | `leaf_msg_skip` | Advance through the `$`-terminated message-string pool to the N-th entry. |
| `0x1ac6` | `leaf_hname_xlate` | Translate a handle-name character (bit7 → `&0x7F + [0xda]` base). |
| `0x1000/0x1021` | `lin_addr_conv*` | Compute linear address (×16) of a func-57h move/exchange descriptor operand. |
| `0x1005/0x1026` | `lin_addr_ems*` | Same, EMS-page form (×0x4000 = 16 KB). |

### Tier 1 — call only Tier 0

| Addr | Name | → callees | Intent |
|------|------|-----------|--------|
| `0x400b` | `con_puts` | `leaf_con_putc` | Print `$`/NUL-terminated string. |
| `0x1438` | `bitmap_test` | `leaf_bitmap_ptrmask` | Test a page's bit in bitmap `[0x9c]`. |
| `0x1445` | `page_alloc_mark` | `leaf_bitmap_ptrmask` | Mark page used (set bit), `dec [0x98]` free count. |
| `0x1459` | `page_free_mark` | `leaf_bitmap_ptrmask` | Mark page free (clear bit), `inc [0x98]`. |
| `0x15f2` | `map_one_page` | `leaf_board_commit` | **Core MAP primitive.** Program one logical→physical window into the board's page registers (`OUT dx,al`, `dx |= 0xC000`) using the phys-page table `[0xbe]` and shadow at `0x157A`. |
| `0x61d` | `count_active_handles` | `leaf_handle_lookup` | Count allocated handles 0..`[0x92]`. |
| `0x185e` | `unmap_all_windows` | `leaf_board_commit` | Write 0 to every window register (clear all mappings). `0x1858` is a thin wrapper. |
| `0x530` | `dealloc_adjust_handles` | `leaf_handle_lookup` | Decrement page counts across handles during dealloc/realloc accounting. |
| `0x75e/0x792` | `map_page_list_seg/phys` | `leaf_board_commit` | Map a caller-supplied list of pages (by segment / by phys page#). |

### Tier 2 — call Tiers 0–1

| Addr | Name | → callees | Intent |
|------|------|-----------|--------|
| `0x16c1` | `save_page_map` | `leaf_board_commit` | Read current board mapping (all windows) into a save buffer (3 bytes/page: window idx + phys page). |
| `0x178c` | `restore_page_map` | `leaf_board_commit` | Write a saved buffer back into the board's window registers. |
| `0xfeb` | `map_from_saved` | `map_one_page` | Map a page referenced from a saved page-map structure (`+2` ptr + base `[0x9e]`). |
| `0x1408` | `save_one_window` | `save_page_map` | Save a single window (stride `[0xb0]`). |
| `0x1416` | `restore_one_window` | `restore_page_map` | Restore a single window. |
| `0x148d` | `handle_page_iter` | `leaf_handle_lookup` | Per-handle page-map walk (used by name/dir funcs). |
| `0x9e3` | `alter_map_worker` | `leaf_handle_lookup`, `map_page_list_*` | Validate handle, read the map-list (count `[si+4]`, far ptr `[si+5]`), map by seg or phys. Backend for 55h/56h. |
| `0x674` | `pagemap_set_thunk` | — | Sub-dispatch for func 4Eh sub-codes (save/restore/get-set). |

### Tier 3 — EMS function handlers (`INT 67h`, AH = 40h–5Dh)

Reached via table `0x366`. Each name encodes the LIM EMS 4.0 function.

| Fn | Addr | Name | Key callees |
|----|------|------|-------------|
| 40h | `0x3ed` | `ems40_get_status` | — (return `[0xB3]`) |
| 41h | `0x3f2` | `ems41_get_pageframe` | — (return frame seg `[0x9a]`-area) |
| 42h | `0x3fd` | `ems42_unalloc_count` | — (free pages `[0x98]`, total) |
| 43h | `0x40c` | `ems43_alloc_pages` | `leaf_handle_lookup`, `bitmap_test`, `page_alloc_mark` |
| 44h | `0x48d` | `ems44_map_page` | `leaf_handle_lookup`, `map_one_page` |
| 45h | `0x4bf` | `ems45_dealloc` | `leaf_handle_lookup`, `page_free_mark`, `dealloc_adjust_handles` |
| 46h | `0x54b` | `ems46_get_version` | — (returns 0x40 = "4.0") |
| 47h | `0x573` | `ems47_save_pagemap` | `leaf_handle_lookup`, `save_page_map` |
| 48h | `0x5c6` | `ems48_restore_pagemap` | `leaf_handle_lookup`, `restore_page_map` |
| 49h | `0x188b` | `ems49_get_pagemap_v3` | (EMS 3.x compat) |
| 4Ah | `0x18b1` | `ems4A_pagemap_jump_v3` | (EMS 3.x compat) |
| 4Bh | `0x612` | `ems4B_handle_count` | `count_active_handles` |
| 4Ch | `0x635` | `ems4C_handle_pages` | `leaf_handle_lookup` |
| 4Dh | `0x64d` | `ems4D_all_handle_pages` | `ems4B_handle_count`, `leaf_handle_lookup` |
| 4Eh | `0x67c` | `ems4E_pagemap_set` | `pagemap_set_thunk` |
| 4Fh | `0x6b8` | `ems4F_partial_pagemap` | `lin_addr_conv`, `map_from_saved`, `restore_page_map` |
| 50h | `0x735` | `ems50_map_multiple` | `leaf_handle_lookup`, `map_page_list_*` |
| 51h | `0x7c7` | `ems51_realloc_pages` | lookup, bitmap, alloc/free, `dealloc_adjust_handles` |
| 52h | `0x898` | `ems52_handle_attr` | `save_page_map`, `leaf_memtest_cell`, `con_puts` (volatile/non-volatile handle backing) |
| 53h | `0x8f7` | `ems53_handle_name` | `leaf_handle_lookup`, `handle_page_iter` |
| 54h | `0x960` | `ems54_handle_dir` | handle-name helpers (`leaf_hname_xlate`) |
| 55h | `0x9cd` | `ems55_alter_map_jump` | `alter_map_worker` |
| 56h | `0xa13` | `ems56_alter_map_call` | `save_page_map`, `alter_map_worker`, `restore_page_map` |
| 57h | `0xb02` | `ems57_move_exchange` | `save_page_map`, `lin_addr_*`, `map_one_page` (move/exchange regions) |
| 58h | `0x10ea` | `ems58_mappable_addrs` | — (return phys-addr array) |
| 59h | `0x1119` | `ems59_hardware_config` | — (raw page count / hardware info) |
| 5Ah | `0x113f` | `ems5A_alloc_raw` | (→ alloc path) |
| 5Bh | `0x115b` | `ems5B_alt_map_regs` | 4 subfunctions (`case.0x1171.*`): get/set alt map register set, sizes, alloc/dealloc |
| 5Ch | `0x1368` | `ems5C_warmboot_prep` | `unmap_all_wrap` |
| 5Dh | `0x1374` | `ems5D_os_functions` | enable/disable OS-only function access |

**AST private range (60h–6Bh):** `ast_ext_validate` (`0x18ff`) dispatches table `0x18e9` — used by AST utilities and by REMM's own detection (it issues `INT 67h/AH=61h` to probe a resident board manager).

### Tier 4 — INIT cluster (device command 0)

| Addr | Name | Intent |
|------|------|--------|
| `0x21bb` | `INIT_main` | Print banner; parse args; detect/size board; build handle, bitmap & page-map tables; save old `INT 67h`; install handler at `0x3A2`; return resident break address in `req+0Eh/+10h`. |
| `0x2893` | `cmdline_parser` | Parse the `DEVICE=REMM.SYS` line (request `+0x12`); per-token dispatch sets handles `[0x92]`, contexts, context depth, page-frame address. |
| `0x4189` | `status_color_out` | Emit colored status/banner text (attribute from `AL`). |
| `0x1852` | `mem_size_probe` | Probe/return board memory size (feeds the page tables). |
| `0x2503` | `leaf_memtest_cell` | RAM verification during sizing ("Testing Memory"). |
| (`0x2f45`, `0x339c`, `0x2651`, `0x1844`, `0x33d2`) | INIT sub-steps | Table allocation, board configuration, page-frame setup. |

### Tier 5 — Roots / entry points

| Addr | Name | Reached by |
|------|------|-----------|
| `0x300` | `L0_strategy` | DOS device strategy call |
| `0x30b` | `L0_dev_dispatch` | DOS device interrupt call → table `0x2E6` |
| `0x3a2` | `L0_int67_handler` | `INT 67h` (all EMS clients) → table `0x366` / `0x18e9` |
| `0x21bb` | `INIT_main` | device command 0 at load time |

---

## 6. Notable findings

1. **Full EMS 4.0.** The 40h–5Dh table is complete, including the 4.0-only set (alter-map-and-jump/call, move/exchange, mappable-address array, alternate map register sets, warm-boot prep, OS-function gating). `ems46_get_version` returns `0x40`.
2. **Private 60h–6Bh handshake.** AST utilities (REX.SYS extended-memory emulator, fASTdisk, SuperSpool) talk to the board through this range; REMM also uses `AH=61h` to detect an already-resident manager.
3. **`GACDXXX0` detection signature.** During init REMM gets the current `INT 67h` owner and compares its name field against `GACDXXX0` (not the usual `EMMXXXX0`) — an AST-specific recognition string distinct from the device's own published name.
4. **EMM chaining / coexistence.** `leaf_board_commit` either drives the board directly (`OUT` to `[0x1bfc]`) or far-calls a previously-installed manager `[0x1bf8]`, with a bypass flag `[0x1c2c]` — designed to coexist under another memory manager.
5. **Warm-boot persistence.** A `0x55AA`-signature state image (handle table + page map) is built in segment `[0x9a]`, supporting non-volatile handles (func 52h) and func 5Ch warm-boot prep.
6. **Hardware autodetect.** Seven LIM/AST base ports are probed with a write/read-back pattern; machine type is read via `INT 15h/C0h`.

---

## 7. Artifacts (in this directory)

| File | Contents |
|------|----------|
| `REMM431.SYS` | The analyzed binary (v4.31) |
| `README.REM` | Original AST BBS readme |
| `names.r2` | radare2 script that re-creates the fully named function set (`r2 -a x86 -b 16 -i names.r2 REMM431.SYS`) |
| `FUNCS.txt` | `afl` function list |
| `CALLGRAPH.txt` / `NAMED_CALLGRAPH.txt` | `aflm` call graph (raw / named) |
| `ALL_FUNCS_DISASM.txt` | Per-function disassembly |
| `seed.r2` / `seed2.r2` | Seeding scripts used to bootstrap analysis |

---

*Generated 2026-06-18 12:29:00 CEST. Version note: v4.31 is the latest standalone REMM.SYS retrievable; v4.70 (`REMM470.ZIP`) is referenced on pcorner.com but that host was unreachable during analysis.*
