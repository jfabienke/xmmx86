# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

> _Last updated: 2026-09-26 15:41 CEST_

Real-mode DOS memory manager (`XMMX86.SYS`): XMS/HMA/A20, LIM EMS 4.0, UMBs
(chipset shadow RAM, PCI host bridges, board-backed UMA), DMA-safe extended memory.
One binary spans 8088 / 286 / 386+. All sources live in the flat `rampage-jit/`
directory. `docs/…` paths below are relative to `rampage-jit/`. The top-level `docs/re/` holds
only the UMB_DRVR / UMBPCI catalogs. The `*-analysis/` dirs are the original
vendor-driver RE. Longer-form engineering notes live in `.claude/memory/`.

## Build & test

```sh
cd rampage-jit
export WATCOM=<open-watcom-root>; export INCLUDE="$WATCOM/h"; export PATH="$WATCOM/armo64:$PATH"

NOCHIP=1 ./build_loadhigh.sh   # lean resident — the byte-identical gate (see below)
./build_loadhigh.sh            # default: + chipset shadow-UMB blob (INIT-only)
./host_test.sh                 # host verification — must be 0 FAIL
```

Composable knobs: `CHIP` (default; `NOCHIP=1` opts out), `PCI=1`, `EMS=1`,
`CACHE=1`, `DMANIC=1` (`RESVKB=` sizes the reserve). `DMANIC` and `CACHE` are not
composable in one build.

`python3 tools/mkfrag.py frag build/board_frags.h` regenerates the JIT fragment
tables. Every entry point (build script, `Makefile`, `host_test.sh`) runs it
first, so do the same before compiling a test by hand. The `Makefile` (`wmake`)
builds the DOS-side validation tools (`xmscheck.exe`, `boardmap.exe`, `umafill.exe`, …)
that run inside 86Box. It does not build the driver.

**Running one host test.** `host_test.sh` has no filter and is `set -e`, so it
stops at the first failing binary. To iterate on one test, copy its `cc` line from
`host_test.sh` (source lists and `-D` flags differ per test: `-DXMM_TIER=0|1`,
`-DPCI_CHIP`, `-DDMA_GATE`, `-DDMA_NIC`), e.g.:

```sh
cc -Wall -Wextra -std=c89 -o /tmp/t xms_umb.c test_xms_umb.c && /tmp/t
```

Each test prints `FAIL  <what>` per failed check plus an `N passed, M failed`
summary, and exits nonzero on any failure. A new `test_*.c` must be wired into
`host_test.sh`, or it never runs.

> **Gotcha:** every build knob writes the same `xmmx86.sys`. Rebuild for the flavor
> you intend before staging a floppy. `build_loadhigh.sh` can exit 0 with a stale
> binary if `wcc` isn't on PATH — set `WATCOM`, `rm -f xmmx86.sys *.obj`, and watch
> the output before trusting a byte-identical check.

## The two hard gates — check both before claiming done

1. **Lean resident is byte-identical.** `NOCHIP=1 ./build_loadhigh.sh` must produce
   **21400 bytes**, sha256 prefix **`1db1a8fad48b3c9f`**. New capability must never
   grow the default resident — it goes in a reclaimable INIT-time blob or behind an
   opt-in knob. If this moves, something landed in the resident that shouldn't have.
2. **Host suite is green.** `./host_test.sh` → **0 FAIL** (~1083 assertions).

Resident tiers (engine bytes): tier0 8088 = 2885, tier1 286 = 7666, tier2 386+ = 7878.
The `.SYS` *file* size is not the resident — it bundles INIT blobs that are reclaimed.

## Architecture (big picture)

- **Low stub + per-tier engine blobs.** `xmmx86.asm` is a small stub that
  `incbin`s three engine blobs (`eng_t{0,1,2}.bin`) and their reloc tables. At
  `DEVICE=` INIT it detects the CPU, places only the matching blob (low or
  auto-loaded high into a verified UMB), and reclaims everything else. `XMM_TIER`
  (0 = 8086 UMB-only, 1 = 286 +EMB/HMA/LOADALL, 2 = 386 +super-fns/unreal,
  no LOADALL; default 2) gates code at compile time. `build_tier` in
  `build_loadhigh.sh` has the per-tier source lists.
- **Relocs are derived, not written.** Each blob is linked as base-0 raw bin at
  three offsets (0, 0x800, 0x1000). Every word that shifts with the base becomes a reloc
  entry (`derive_reloc`). Segment order `CODE ITEXT DATA BSS CODE40 CODEINIT`
  is load-bearing. The resident end is the DGROUP end, and `CODE40` (EMS 4.0-only
  handlers) plus `CODEINIT` (INIT-only detect code) sit past it so they can be
  reclaimed.
- **Optional capabilities are separate blobs.** `CHIP` (`chip_head.asm` + `chipset_umb`/`ck286`/`ck_shadow`/
  `umamap`), `EMS` (`ems_head.asm` + `ems_*`/`board`/`jit`), and `CACHE`
  (`cache_head.asm` + `cache_*`) each link their own base-0 blob with an entry table
  at offset 0. The stub runs or places them at INIT and reclaims them when unused.
  The CHIP pre-pass runs before `uma_find`, which write/read-back verifies every
  candidate UMB. That verify gate is the safety backstop for all shadow-UMB
  work.
- **Provider seam.** `mm_provider.h` is one ops table (caps flags + `MM_UNSUP`
  stubs) over four backing classes: board / chipset / static / extended.
  `mm_adapt_board.c` and `mm_adapt_chipset.c` wrap the EMS emitters and the
  cache-kit-style `chipset_ops_t` (`ck286.c`, `ck_shadow.c`, `ck_pci.c`).
  `mm_plan.c` (`mm_arbitrate`) sets policy: chipset → UMB, board → EMS, with the
  EMS frame excluded from UMB candidates. `ck_hal.h`/`ck_io.c` (and the leaner `bd_io.c` for blobs) are
  the port-I/O HAL where the host-sim switch lives.
- **JIT board emitters.** Per-board map primitives are NASM templates in `frag/`.
  `tools/mkfrag.py` turns them into `build/board_frags.h`, which `board.c`
  (`frag_synthesize`/`bd_synthesize_map`) uses to emit branchless `OUT` sequences.
  The `VID_*` enum and the ROLES table in `mkfrag.py` must stay in sync. See
  `docs/JIT_FRAGMENTS.md`.
- **Generated data.** `ck_pci_data.h` is generated by `../tools/mkpcidata.py` from
  a gitignored reference binary. Don't hand-edit it.

## Code conventions

- **Host-sim discipline.** `#if defined(__WATCOMC__)` = the real target (actual port
  I/O); `#else` = the host simulation used by the test suite. Every hardware path
  needs both so it stays host-testable.
- **Keep the resident lean.** Opcode-bloating code (`inpw`/`outpw`, 32-bit ops, far
  reads) belongs in blob-only files (`ck_shadow.c`, `ck_pci.c`, …), never in the
  resident engine.
- **Boards are data, not code.** Adding a board is a `board_descriptor_t` + an
  emitter family. Follow `docs/ADD_A_BOARD.md`; new boards need goldens in
  `test_frag_parity.c`, `test_ems_board.c`, and `test_board_detect.c`.
- C89, 16-bit real mode (Open Watcom + NASM).

## Reverse-engineering discipline

- **Never guess a register.** Every `[CONFIRMED]` line in `docs/re/` cites a disasm
  offset, a datasheet, or emulator source. Unproven bits are `[INFERRED]` and stay
  host-golden + real-iron-gated until validated. A plausible-but-unverified register
  write is worse than no feature.
- **Never commit vendor binaries.** Drivers/ROMs pulled for RE stay in the gitignored
  `artifacts/`. Findings are tracked; binaries are not. See `NOTICE.md`.
- **Record findings** in `docs/re/<device>.md` using `docs/re/TEMPLATE.md`.

## Validation honesty

State the tier plainly and never overclaim:

- **emulator-proven** — validated end-to-end on 86Box (board emitters; chipset UMBs
  on NEAT/SCAT/SCAMP; PCI UMBs on 430VX).
- **host-golden** — passes host goldens only.
- **real-iron-gated** — cannot be validated on any emulator we have (86Box models
  neither the chipset non-cacheable registers nor autonomous bus-master DMA), so the
  DMA-coherency paths await real hardware. Say so; don't imply proof that isn't there.

## 86Box harness hygiene

Run headless and always reap the process:

```sh
QT_QPA_PLATFORM=offscreen timeout -s KILL <N> <86box> -N -P <profile>
pkill -9 -f <profile>    # then pgrep to verify it's gone
```

Use a scratch profile directory per machine class; keep the CMOS/nvr consistent with
the config's `mem_size`. Postcard output goes to stderr.
