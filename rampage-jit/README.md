# rampage-jit

A bare-metal, real-mode (16-bit MS-DOS) memory manager and **JIT
code-generation engine** for the **AST RAMpage! 286** expanded-memory board.
It drives the mapping ASIC's I/O registers directly, deliberately bypassing
`REMM.SYS` / `REX.SYS` and the entire LIM/EMS 4.0 software stack (handles,
process-IDs, context save/restore, page-map directories). The result is a tiny
set of branchless, immediate-value register pokes synthesized at runtime.

> _Last updated: 2026-06-18 16:38 CEST_

## Why JIT?

The mapping math reduces to two shift-and-OR forms (`win << 2` and
`(page << 2) | 2`), so the manager can emit hardcoded `OUT` sequences with no
runtime shifts, lookups, branches, or register-preservation overhead. Each
mapping primitive is a straight line of immediates poked into a code buffer
and called.

## Provenance

Every register encoding here was reverse-engineered from **REMM.SYS v4.31**
(radare2) and cross-checked against the scanned *Rampage 286 User Manual*
(1986). The full analysis lives in `../remm-analysis/v431/`:

- `REMM431_ANALYSIS.md` — annotated call graph of the driver (82 routines).
- `REMM_HARDWARE_INTERFACE.md` — the authoritative register spec with
  `[CONFIRMED]` / `[INFERRED]` evidence tags.

A condensed register cheat-sheet for this project is in
[`docs/HARDWARE_INTERFACE.md`](docs/HARDWARE_INTERFACE.md).

## Hardware interface (summary)

A single DIP-switch base (e.g. `0x0218`) makes the ASIC decode 8 I/O ports;
the **high address nibble selects the register bank**:

| Port            | Bank   | Role                                   |
|-----------------|--------|----------------------------------------|
| `BASE`          | 0x0    | Page (DRAM bank) register + status read|
| `BASE+1`        | 0x0    | Mode value                             |
| `BASE\|0x4001`  | 0x4    | Global map enable / commit (write `1`) |
| `BASE\|0x8000`  | 0x8    | Control / reset / unmap                |
| `BASE\|0xC000`  | 0xC    | Mapping (window-select) data           |

**Map window `W` (16 KB slot, 0..63) ⇐ physical DRAM page `P` (0..511):**

```
OUT BASE|0xC000, (W << 2)      ; window select
OUT BASE|0xC001, attr          ; attribute
OUT BASE,        (P << 2) | 2  ; physical page (16-bit; bit1 = active)
OUT BASE|0x4001, 1             ; commit
```

## Layout

```
rampage.h     hardware constants, RampageConfig, JIT prototypes, #pragma aux
jit.c         JIT emitters: synthesize_map_page, synthesize_batch_context_swap
driver.asm    NASM primitives: verify_uma_target_active, execute_nasm_unmap
main.c        pre-flight test bench (golden-vector verify + guarded HW exec)
bench.c       integration harness: contention sweep -> map -> status -> bus-master strike
Makefile      Open Watcom wmake build  ->  test.exe, bench.exe
host_test.sh  host (clang/gcc) byte-verification for CI
docs/         hardware-interface cheat-sheet; QEMU_RUN.md, 86BOX_NEAT.md (emulation runs)
```

Emulation/validation logs: [`docs/QEMU_RUN.md`](docs/QEMU_RUN.md) (real-x86
execution under QEMU) and [`docs/86BOX_NEAT.md`](docs/86BOX_NEAT.md)
(register-accurate NEAT-286 under 86Box: detection fix + the NEAT-model note on
why a live shadow-fill isn't demonstrable on 86Box).

## Build & run

**DOS target** (Open Watcom + NASM). A native Apple-Silicon Open Watcom v2
build lives at `../macos-open-watcom/open-watcom-v2/rel`; point the env at it:

```sh
export WATCOM="$HOME/Development/macos-open-watcom/open-watcom-v2/rel"
export PATH="$WATCOM/armo64:$PATH"     # armo64 = native arm64 macOS binaries
export INCLUDE="$WATCOM/h"
wmake                  # -> test.exe (verification) and bench.exe (integration)
wmake clean
```

This is verified working: `wcc` (16-bit) + `nasm` + `wlink` produce DOS MZ
executables natively on arm64, with no unresolved externals. Run the `.exe`s
under DOSBox / FreeDOS (they do no hardware I/O in their default modes).

On the real bench, add the on-hardware path (executes the emitted block, reads
the active bit, runs the four-step strike):

```sh
wcc -ms -0 -s -DRUN_ON_HARDWARE -fo=bench.obj bench.c   # then wlink as in Makefile
```

**Host verification** (no DOS toolchain, no hardware — validates the emitted
opcodes against golden vectors; suitable for CI):

```sh
sh host_test.sh        # expected: result: 7 passed, 0 failed
cc -o bench_host jit.c bench.c && ./bench_host   # bench dry-run plan
```

## Critical constraints (read before extending)

These come straight from the binary/manual and are easy to get wrong:

1. **Commit per window.** REMM commits on *every* mapped page and never
   batches behind one trailing write to `BASE|0x4001`. The batch emitter
   commits per iteration. A single trailing commit is **unverified** and may
   leave all but the last window unmapped — bench-test before relying on it.
2. **Preserve the caller's interrupt flag.** Emitted blocks use
   `PUSHF; CLI … POPF`, never a bare `CLI … STI` (which would re-enable
   interrupts in an already-masked context). Matches REMM.
3. **Near vs far RET.** Emitted blocks end in a **near** `RET` (`0xC3`) — call
   them with a *near* `CALL` from the same code segment. To run a block from a
   data buffer (different segment), patch the trailing byte to far `RET`
   (`0xCB`) and far-call it; `main.c`'s `RUN_ON_HARDWARE` path shows this.
4. **EMS ≠ XMS ≠ HMA.** These registers do *expanded* (bank-switched, <1 MB)
   memory only. The board's linear/extended pool is a separate SW2 config and
   is **not** reached through the mapping registers. There is no path to
   bank-switch a window into the HMA.
5. **Bus-mastering into a window** works only once the window is committed,
   the peripheral is a true 16-bit ISA bus master (`MASTER#`), and the AST
   card wins the memory cycle for that UMA address. Prototype it early.

## Status

Hardware register interface fully characterized and unit-verified at the byte
level (host CI). Not yet exercised on physical hardware — the
`RUN_ON_HARDWARE` path and the integration harness (contention sweep → map →
status read-back → bus-master strike) are the next milestone.
