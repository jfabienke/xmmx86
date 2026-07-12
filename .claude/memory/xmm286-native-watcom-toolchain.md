---
name: xmm286-native-watcom-toolchain
description: "How to build XMMx86's DOS target (XMMX86.SYS) natively on this Mac — a native ARM Open Watcom exists; set WATCOM + INCLUDE + PATH, then build_loadhigh.sh"
metadata: 
  node_type: memory
  type: reference
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

The XMMx86 DOS target **can be built on this macOS (arm64) machine** — no VM/emulator
needed for the compile. A native Open Watcom v2 build (16-bit `wcc`, `wlink`, `wmake`)
plus Homebrew `nasm` (3.01) are installed. This was non-obvious: Watcom is NOT on PATH,
and the build script relies on `WATCOM` + the `INCLUDE` env var being set (it sets neither).

**Toolchain location:** `$HOME/Development/macos-open-watcom/open-watcom-v2/rel`
- Native arm64 macOS binaries: `.../rel/armo64/` (has `wcc`, `wlink`, `wmake`). `wcc`
  reports "Open Watcom C x86 16-bit Optimizing Compiler Version 2.0 beta". (`binl/` is
  Linux; `armo64` is the one to use on this Mac.)
- Headers: `.../rel/h/` (stdint.h, string.h, dos.h, …). 286 libs: `.../rel/lib286/dos`.
- `nasm` at `/opt/homebrew/bin/nasm`.

**Invocation (prepend to any target build in `rampage-jit/`):**
```sh
export WATCOM=$HOME/Development/macos-open-watcom/open-watcom-v2/rel
export PATH="$WATCOM/armo64:/opt/homebrew/bin:$PATH"
export INCLUDE="$WATCOM/h"          # REQUIRED — build_loadhigh.sh doesn't set it; wcc errors E1055 "Unable to open 'stdint.h'" without it
```
**⚠️ SILENT-FAILURE TRAP (bit me 2026-07-02):** `build_loadhigh.sh` has NO `set -e` and
**exits 0 even when `wcc: command not found`** (i.e. `WATCOM`/PATH not set). It leaves the
PREVIOUS `xmmx86.sys` in place, so a byte-identical check run in a shell WITHOUT the env
set silently compares a STALE binary and "passes" against whatever was last built. ALWAYS,
before a byte-identical gate: (1) set WATCOM+PATH+INCLUDE, (2) `rm -f xmmx86.sys *.obj`,
(3) run build_loadhigh.sh with output VISIBLE and confirm `built xmmx86.sys (…bytes)` +
no `command not found`. Env does NOT persist between separate shell invocations. The safe
neutrality test is a `git worktree add --detach <commit>` + clean build there.
Then:
- **⚠️ DEFAULT CHANGED 2026-07-05: chipset shadow-RAM UMB provisioning (#126) is now ON BY
  DEFAULT.** `./build_loadhigh.sh` (default) now builds ~30334 bytes (CHIP blob included, INIT-only
  reclaimed). **The 21400-byte / sha `1db1a8fad48b3c9f` byte-identical gate now requires
  `NOCHIP=1 ./build_loadhigh.sh`** (the lean resident, no chipset UMBs). VERIFIED baseline 2026-07-02
  (clean arm64 Watcom, worktree-isolated) still holds for the NOCHIP build. So any byte-identical check
  must add `NOCHIP=1`. The EARLIER-recorded `a69c3c98d5f5b2b0` (RE-BASED at the #73 promotion) is
  STALE vs the current tree — the a69c→1db1 shift predates the board-RE Phase 3 (the committed
  Phase-2/matrix tree 3555da2 ALSO clean-builds 1db1a8fa), all host+target tests are green at
  1db1a8fa, and it is almost certainly an artifact of earlier "byte-identical" checks passing
  against a stale binary via the trap above (origin un-bisected; NOT a known functional
  regression — size unchanged, deterministic). Re-base the gate to 1db1a8fa; re-verify with a
  clean build if in doubt. Pre-#73-promotion baseline was 20706 / `ENG_END tier2=0x2cda`.
- `CACHE=1 ./build_loadhigh.sh` → CACHE-blob target. Baseline (2026-07-02):
  `ENG_END_CACHE=0x100c`, blob FULL=4754, `xmmx86.sys` 33462 bytes (auto-high pins
  board pages as UMA via cache_uma_pin).
- `EMS=1 ./build_loadhigh.sh` → EMS-blob target. The `LOADHIGH` arg is now a NO-OP
  (accepted for compatibility); `LHTRACE=1` env gates the stub trace.
- Env knobs (build_loadhigh.sh): `CACHE=1`, `EMS=1`, `CACHE_XCFLAGS=...`, `LHTRACE=1`.

**Why it matters:** lets us build-verify target changes (byte-identical check for
host-only work; link/size check for blob work) directly, instead of assuming
target-neutrality. The [[xmm286-loadhigh-design]] byte-identical discipline is now
locally checkable. Host correctness still runs via `./host_test.sh` (native `cc`,
`__WATCOMC__` undefined). Related: [[xmm286-ramboard-caching]], [[xmm286-86box-isolation]]
(86Box is still needed for *runtime* board validation; this is compile/link only).
