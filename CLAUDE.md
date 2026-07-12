# XMMx86 — project instructions

Real-mode DOS memory manager (`XMMX86.SYS`): XMS/HMA/A20, LIM EMS 4.0, UMBs
(chipset shadow RAM, PCI host bridges, board-backed UMA), DMA-safe extended memory.
One binary spans 8088 / 286 / 386+. All sources live in `rampage-jit/`.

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
