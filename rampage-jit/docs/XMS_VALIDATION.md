# XMM286 emulator validation (86Box + QEMU)

_86Box runs: 2026-06-20 06:02 → 18:18 CEST · 86Box v6.0 (source build) ·
FreeDOS 1.3 · machine `ami286`, `mem_size=2048` (1 MB extended), `gfxcard=cga`,
headless (`offscreen`)._

_QEMU runs: 2026-06-20 17:44 + 18:20 CEST · qemu-system-i386 10.2.0 (TCG) ·
FreeDOS 1.3 · `-m 16` (15 MB extended) · headless — used for the 386 unreal-mode
path, since no 386 machine ROM is available for 86Box here (only `ami286`)._

Two complementary validations on the emulated 286:

1. **`xmscheck.exe`** — drives the XMM286 engine **directly** (linked in) against
   real extended memory. Proves the engine logic.
2. **`xmsload.exe`** — exercises the **resident `XMM286.SYS` driver** through the
   real **INT 2Fh** XMS interface (`DEVICE=XMM286.SYS` in `CONFIG.SYS`). Proves
   the device-driver packaging + register trampoline end to end, exactly as a
   real DOS XMS client would see it.

Both write each line to `A:\RESULT.TXT` with an append-open/close (committed
immediately, so a fault/reset still leaves a trail). Config: `box_xms.cfg`.

## Result

```
XMM286 on-hardware check
------------------------
CPU type      : 2 (2=286, 3=386)
Extended mem  : 1024 KB above 1 MB
  PASS  extended pool present
  PASS  HMA reported to exist
  PASS  A20 local enable ok
  PASS  A20 physically enabled
  PASS  HMA request ok
  PASS  HMA release ok
  PASS  EMB alloc 4 KB ok
  PASS  EMB lock ok
EMB linear    : 00100000
  PASS  EMB move via INT 15h/87h (conv<->ext)
LOADALL gate  : cpu=2 emb=00100000 a20=1
LOADALL conv->ext ...
LOADALL ext->conv ...
  PASS  LOADALL round trip conv<->ext
RESULT: 10 passed, 0 failed
```

**The XMM286 engine is functionally validated on a real 286 environment**, end
to end:

| Capability | Validated on 86Box |
|---|---|
| CPU detection (`ck_cpu_type`) | ✅ reports 286 |
| Extended-memory sizing (INT 15h AH=88h) | ✅ 1024 KB above 1 MB |
| A20 manager (KBC method + 1 MB wrap-test query) | ✅ enable + physical query |
| HMA request/release | ✅ |
| EMB allocate + lock (linear == physical) | ✅ EMB at `0x00100000` |
| **EMB block move (INT 15h AH=87h) conv↔ext** | ✅ byte-verified round trip |
| **286 LOADALL block move conv↔ext** | ✅ byte-verified round trip (no fault) |
| **386 unreal-mode block move conv↔ext** | ✅ byte-verified round trip (QEMU) |
| **Fast-mover self-test auto-enables `g_fast`** | ✅ 286 + 386; resident via first Move |

The block-move data path works through the **correctness-first** (INT 15h/87h)
mover — a conventional→extended→conventional round trip verified byte-for-byte.

## Resident driver validation (the `xmsload` run, via INT 2Fh)

`DEVICE=XMM286.SYS` loads at boot; `xmsload.exe` then detects and calls it
purely through the public XMS interface (INT 2Fh `4300h`/`4310h` + the far-call
entry point) — no engine linkage. This is the real packaging path.

```
XMM286.SYS client check (via INT 2Fh)
-------------------------------------
INT 2Fh 4300h -> AL=80
  PASS  XMM installed (AL=80h)
Get Version  -> AX=0300 DX=0001
  PASS  version == 0x0300
  PASS  HMA-exists flag (DX bit0)
Query Free   -> largest=931 KB total=931 KB
  PASS  free memory reported
  PASS  Allocate 4 KB (AX=1)
Lock handle  -> DX:BX=0011:7400
  PASS  Lock (AX=1)
  PASS  locked linear in ext memory (>= 1 MB)
RESULT: 7 passed, 0 failed
```

**The resident `XMM286.SYS` driver loads, is detected, and serves XMS through
INT 2Fh end to end** — install check, Get Version (`0x0300` + HMA flag), Query
Free, Allocate, and Lock into extended memory all pass against the live driver.

Two driver-specific points worth recording:

- **The init crash (#65) was a register-preservation bug**, found by video-marker
  bisection: the entry trampoline switched to the private stack (small-model C
  needs `SS=DS`) but returned to the caller without restoring **DS/ES**, so the
  boot-time XMS prober resumed with our driver segment in `DS`/`ES` and faulted.
  The fix restores the caller's `DS`/`ES` (and `SS:SP`) before `retf`; an XMS
  call must preserve them, only `AX/BX/CX/DX/SI/DI` carry results.
- **The locked block lands at `0x117400`, not `0x100000`** — and free is 931 KB,
  not 1024 KB — because a boot-time XMS client already holds the pool base. The
  driver is correct; the handle legitimately sits above the base. (`xmscheck`,
  run before any client allocates, still sees the pristine `0x100000`.)

## LOADALL fast path: validated

The 286 LOADALL block move now **executes correctly on 86Box** — a
conventional→extended→conventional round trip via `0F 05`, byte-verified, with
DOS continuing normally afterward (so the CS:IP resume, SS:SP preservation, and
IDT restore are all sound). It is still **gated behind `A:\LOADALL.GO`** so the
default run stays decoupled from the fast path; create the sentinel to exercise
it.

The bring-up draft triple-faulted; three bugs were found and fixed against the
86Box `opLOADALL` reader (the de-facto reference), all now reflected in
`xms_loadall.h` + `loadall.asm`:

1. **Buffer layout was shifted −6 from FLAGS onward.** The draft used a layout
   variant with FLAGS at `+0x12`/IP at `+0x14`; the real 286 (and 86Box) put
   **TR sel `+0x16`, FLAGS `+0x18`, IP `+0x1A`**, the GP/seg block at
   `+0x1E..+0x34`, and the descriptor caches at `+0x36..+0x60`. LOADALL was
   reading IP/CS/SS from garbage → triple fault.
2. **GDT/IDT byte order.** The draft did `SGDT`/`SIDT` straight into the buffer,
   but `SGDT` stores `[limit, base]` while LOADALL reads `[base, limit]`. They
   are now written in LOADALL order, and the **IDT is forced to the real-mode
   IVT (base 0, limit 0x3FF)** so the post-LOADALL `sti` keeps using real-mode
   vectors.
3. **Physical 0x800 (DOS-owned) was clobbered.** The 102 bytes at the fixed
   LOADALL buffer address are now saved before and restored after the move.

A20 note: INT 15h/87h leaves A20 indeterminate (often off), so the harness
re-enables A20 in the LOADALL gate and prints the gate state
(`cpu=2 emb=00100000 a20=1`) before attempting the move.

The portable INT 15h/87h mover remains the **default** (`g_xfer` `g_fast=0`);
LOADALL is the validated 286 speed path, ready to enable (and the shared core
for the DMA packet primitives, #64).

## 386 unreal-mode fast path: validated (QEMU)

The 386 unreal-mode mover (`unreal.asm` / `g_xfer_unreal`) is validated through
the **full `g_xfer` dispatch** on a 386-class CPU (QEMU i386): `xmscheck` flips
`g_xfer_set_fast(1)`, so `g_xfer_copy_lin` routes 386+ to the unreal backend,
and the conventional→extended→conventional round trip is byte-verified.

```
CPU type      : 3 (2=286, 3=386)
...
UNREAL gate   : cpu=3 emb=00100000 a20=1
UNREAL conv->ext ...
UNREAL ext->conv ...
  PASS  UNREAL round trip conv<->ext
RESULT: 10 passed, 0 failed
```

This exercises the whole path: a plain CR0.PE toggle (no KBC reset), an `lgdt`
of the flat 4 GB-limit data descriptor, loading DS/ES under PE, dropping back to
real mode **without reloading them** so the 4 GB limit persists ("unreal mode"),
then `a32 rep movsd`/`movsb` between 32-bit linear addresses (base 0). DOS
continues normally afterward, so the unreal→real transition is clean. A20 is
forced on in the gate (as for LOADALL). Gated behind `A:\UNREAL.GO`.

**Both CPU-native fast movers are validated** — 286 LOADALL (86Box) and 386
unreal (QEMU).

## Fast-mover self-test: enables the fast path per-machine (#64)

`g_xfer_self_test(scratch)` round-trips a 16-byte pattern conv → ext(scratch) →
conv through the CPU-native mover (forced on) and compares byte-for-byte; it
enables `g_fast` **only if it verifies**, else leaves the INT 15h/87h fallback.
This proves the fast path *on this machine* instead of trusting a compile-time
default. Validated three ways:

- **Host** (`test_gxfer`): 386/286 self-tests enable `g_fast`; 8086 (no >1 MB
  mover) fails the test and leaves the fallback selected. (31/31.)
- **`xmscheck`** drives it explicitly post-init: `Fast mover: ENABLED
  (self-test passed)` on both the 286 (86Box, LOADALL) and the 386 (QEMU,
  unreal). (11/11 each.)
- **Resident `XMM286.SYS`** runs it through the real INT 2Fh dispatch (below).

**Deferred to the first XMS Move, not run at init.** A boot-time LOADALL *hangs*
the kernel: the self-test completes (verified by video markers — A20 up,
round trip, A20 down all return), but running LOADALL during CONFIG.SYS device
init leaves the machine unable to continue (the mid-init kernel context is too
fragile; it forces GDTR/IDTR and is harmless only post-boot). So the resident
driver does **not** self-test at `DEVICE=` load — `fast_path_ensure()` runs once
on the first XMS Move (0Bh), in normal runtime context, allocating a throwaway
1 KB EMB block as scratch (no pool-layout/HMA assumptions) with A20 held up by
the Move handler. The `xmsload` client proves the whole resident path:

```
INT 2Fh 4300h -> AL=80 ... PASS  XMM installed
... version / query / allocate / lock ...
  PASS  Move round trip conv<->ext (resident fast path)
RESULT: 8 passed, 0 failed
```

The first Move triggers the deferred self-test (LOADALL on the 286), enables the
fast path, and the conventional↔extended round trip is byte-verified — through
the actual driver entry point, with the machine booting and running normally.

## Copydown split (#66): init code discarded after INIT

The init-only code is segregated into an `_ITEXT` segment (asm `do_init` plus the
per-module `*_init`/`g_xfer_init`/`xms_driver_init` functions, tagged with
`#pragma code_seg("_ITEXT","ITEXT")`). A wlink `ORDER CLNAME CODE DATA BSS ITEXT`
directive places `_ITEXT` **after `_BSS`**, so the driver reports its resident end
at `init_base` (the `_ITEXT` start) and DOS reclaims the init code once INIT
returns. Ordering `_ITEXT` last also forces wlink to emit `_BSS` into the raw
image as zeros (the file grows by the BSS size; resident RAM does not).

Functions that the runtime path can still reach are deliberately **kept resident**
— `xms_a20_select` (the `a20_apply` fallback) and `ext_mem_base_kb` (the
`mm_extended` provider). Map: resident end `init_base = 0x3004` (~12.0 KB),
`_ITEXT = 556 B` reclaimed. Validated on 86Box: the resident driver still boots
and passes the full `xmsload` round trip (8/8) with the init code excluded — so
no runtime-reachable code was misfiled into the discarded segment.

This split is also the prerequisite for #67 (load-high): self-relocation copies
only `[0, init_base)` into a UMB/HMA.

## Load-high (#67): UMB-at-INIT implemented; full validation environment-blocked

_Status as of 2026-06-22 13:00 CEST (post-`DOS=HIGH` hang now root-caused — see below)._

**Architecture (built, see `build_loadhigh.sh`).** The driver is split into a
relocatable base-0 engine blob (`xmmeng.asm` + the C engine + movers, linked CODE/
ITEXT/DATA/BSS so the lazy `xms_driver_init` stays resident) and a low stub
(`xmm286.asm`) that incbin's the blob plus an in-place reloc table. At DEVICE=
INIT the stub places the engine one of two ways:

- **`-dLOADHIGH` (opt-in):** `uma_find` verifies free UMA RAM (write/read/restore
  probe, D000h–EFFFh, each paragraph bracketed CLI/STI), copies the engine
  directly into a claimed UMB at offset 0 (no reloc, no INT 21h 48h — the manager
  owns the RAM), points the resident INT 2Fh trampoline at it, and reports a
  stub-only resident-end. DOS keeps only the stub; the engine lives in UMA.
- **default (low):** relocate the engine in place via the reloc table and run it
  resident low. No conventional saving, but boots everywhere — so the *default*
  build never runs a destructive UMA probe at boot.

**Reloc table.** Derived by linking the engine at three bases (0/0x800/0x1000)
and recording every word that shifts by the base delta in *both* steps — 358
entries, complete coverage. Engine ~9098 B, `ENG_END`/DGROUP `0x31f4`.

**De-risked + validated mechanism (committed earlier):** the relocatable engine
runs from an arbitrary offset and the in-place-relocated engine drives `DOS=HIGH`
(kernel buffers into the HMA) — i.e. relocation works and coexists with DOS in
the HMA.

**Three environment/tooling walls that block *full* validation here:**
1. **No usable UMA on the dev `ami286`** — shadow RAM is disabled, so C000h–EFFFh
   is open bus. The `-dLOADHIGH` verify-and-claim can't run on this machine;
   validating it needs a UMA-capable rig (ami286 with CMOS shadow enabled, or a
   NEAT board the driver programs). Hence load-high ships opt-in, not default.
2. **Post-`DOS=HIGH` hang — ROOT-CAUSED (FreeDOS-specific; not a load-high or
   engine bug).** With `DOS=HIGH` on **FreeDOS**, boot reaches "Kernel: allocated
   NN Diskbuffers in HMA" then hangs. Full diagnosis below ("Post-`DOS=HIGH` hang:
   root cause"). Summary: it is **not** relocation, **not** the mover, and **not**
   the Move (which returns success) — it is FreeDOS re-entering its HMA-resident
   kernel via `int 21h` with A20 dropped. **MS-DOS 5.0/6.22 are unaffected** (they
   use a low `int 21h` entry stub). The default-low driver serves XMS fine
   *without* DOS=HIGH regardless.
3. ~~No flush-on-hang trace channel.~~ **RESOLVED.** 86Box's `char_file` serial
   buffers and is empty after a `kill`, but the ISA POST card (`postcard_enabled=1`)
   logs each port-80h write to **stderr** (`[POST80] XX`, flush-on-write), and the
   patched build also dumps screen text + CPU/BDA state there. Drivers emit trace
   via `out 80h, al`. Capture 86Box **stdout** (`2>&1`), not the `-L` logfile.

**TODO (next, when a UMA rig is available):** runtime `/CLAIM=` `/EXCLUDE=`
`/VERIFY` parsing + a `55 AA` ROM-signature pre-check in `uma_find`; then promote
load-high from opt-in to auto-detect. For FreeDOS+DOS=HIGH support, see the fix
direction in "Post-`DOS=HIGH` hang" below.

## Post-`DOS=HIGH` hang: root cause (2026-06-22)

The `DOS=HIGH` hang from wall #2 is **FreeDOS-specific** and fully traced. It is
*not* a load-high, relocation, mover, or Move-correctness bug — it is FreeDOS
re-entering its HMA-resident kernel through `int 21h` after A20 has been dropped.

**The chain (FreeDOS 1.3 kernel 2042, `DEVICE=XMM286.SYS` + `DOS=HIGH`, ami286):**

1. **Go-high succeeds.** The kernel requests the HMA (XMS `01h`), `fmemcpy`s
   `HMA_TEXT` to `0xFFFF:` (`inithma.c MoveKernel`), and fills the HMA with disk
   buffers — printing "Kernel: allocated 43 Diskbuffers = 22876 Bytes in HMA".
   Every kernel interrupt vector now points **straight into `0xFFFF:xxxx`**
   (`kernel.asm` relocation trampolines). `forceEnableA20` only self-heals A20
   *after* the entry-point fetch, so A20 must already be on at entry.
2. **The kernel execs the shell with A20 disabled.** `load_transfer →
   exec_user(irp,1) → _DISABLEA20` (`task.c:394`) issues XMS Local Disable A20
   (`06h`) before transferring to COMMAND.COM — FreeDOS does this for *every*
   program exec. A standards-honouring XMS manager (ours) drops A20.
3. **FreeCOM swaps out — and our Move succeeds.** At startup FreeCOM's `kswap`
   allocates an EMB (`09h`) and moves its transient out (`0Bh`, `cswap.asm
   XMSexec`). **Stub-trace confirmed our `0Bh` returns `AX=1` (success)** with
   correct data (A20 is bracketed on around the copy). FreeCOM does *not* check the
   result (`;;TODO: test of result`, `cswap.asm:345`).
4. **The hang.** FreeCOM's resident stub then does `int 21h` (resize `4Ah` + exec
   `4Bh`) into the kernel. The vector points at `0xFFFF:xxxx`; with A20 off (from
   step 2) the fetch wraps to low memory → garbage → hang. Last screen line is the
   buffer message; the CPU then wanders the BIOS timer ISR / low segments.

**Why MS-DOS 5.0/6.22 are immune:** their `int 21h` entry stub stays in **low**
memory and re-enables A20 there before jumping into the HMA, so the exec-time
disable is harmless. FreeDOS has no such shim (it vectors direct to `0xFFFF:`).
(MS-DOS 6.22 + XMM286 + DOS=HIGH booted clean earlier in the project; re-confirming
it is currently environment-blocked — MS-DOS won't boot in the post-`/tmp`-cleanup
86Box env, unrelated to the driver.)

**Ruled out along the way:**
- *The LOADALL mover.* `loadall_move` does clobber AX/ES/FLAGS, but the `xms_entry`
  wrapper restores all caller regs from `g_regs`, so resident clients (FreeCOM via
  the entry point) are unaffected; only *direct* callers (xmscheck) see it.
- *The Move data / A20-during-move.* Bracketing the Move with Local Enable/Disable
  A20 (a correct, spec-compliant fix — `xms_emb.c`, kept) did not change the hang;
  the Move already had A20 on and returns success.
- *A blanket "keep A20 on while the HMA is allocated" guard.* This **regressed
  MS-DOS** — its go-high A20 self-test (`05/06/05` = enable, *disable*, enable)
  sees A20 stuck-on and fails. Reverted. The real fix cannot suppress Disable
  globally.

**Fix direction (design, not yet implemented):** A20 must remain *toggleable* for
client self-tests yet be guaranteed on whenever the HMA-resident kernel is
entered. The proven pattern is a **low `int 21h` entry shim that re-enables A20**
(as MS-DOS and HIMEM do), rather than forcing A20 permanently on. This is a real
design change for FreeDOS+DOS=HIGH coexistence; MS-DOS 5.0/6.22 (the primary
targets) need nothing. Default-low XMS without DOS=HIGH is unaffected.

**Method note (reusable):** instrument the **resident stub** (`xmm286.asm`
`xms_entry_tramp`, `-dSTUBTRACE`), never the relocatable engine — adding code to
the engine perturbs the diff-derived reloc table and corrupts it. The stub is not
relocated, so a far-CALL wrapper that emits the Move result via `out 80h, al` is
safe. The trace stream is `[POST80] XX` on 86Box stdout.

## HMA budget across DOS versions (#67 evidence)

_Measured 2026-06-22 05:52 CEST._

To decide whether the engine could live in the HMA *alongside* `DOS=HIGH` (the
"carve the HMA, leave DOS its known slice" idea), each DOS was booted with a
minimal `CONFIG.SYS` (`DEVICE=HIMEM.SYS` + `DOS=HIGH`, default `BUFFERS`) and a
probe (`hmamap.com`) queried the DOS HMA manager: `INT 2Fh AX=4A01h` returns
`BX` = largest free HMA block and `ES:DI` = its start. `ES=FFFF`, so `DI` is DOS's
kernel HMA high-water and `DI+BX` is the top of DOS's free pool. The HMA is
65,520 B (~64 KB).

| Version | Machine | kstart (`DI`) | free (`BX`) | DOS uses | pool to `0xFFF0`? |
|---|---|---|---|---|---|
| MS-DOS 5.0 | ami286 | `0xC3F0` | `0x3C10` (~15.0 KB) | ~49 KB | yes |
| MS-DOS 6.22 | ami286 | `0xC7F0` | `0x3810` (~14.0 KB) | ~50 KB | yes |
| FreeDOS 7.10 + HIMEMX | Pentium | `0xCE60` | `0x319F` (~12.4 KB) | ~52 KB | yes |
| MS-DOS 7.0 / Win95 | Pentium | `0xCDD0` | `0x0240` (576 B) | ~63 KB | no — top also used |
| MS-DOS 7.1 / Win98 | Pentium | `0xE480` | `0x0240` (576 B) | ~63 KB | no — top also used |

Notes:
- **FreeDOS without an XMS driver** keeps its HMA private (no `INT 2Fh 4300h`, no
  `4A01` pool); it needs HIMEMX/JEMMEX loaded to expose XMS. HimemX (v3.40) is
  386+, so FreeDOS+HIMEMX was measured on the Pentium.
- **MS-DOS 7.0/7.1 require a 386+** ("This version of Windows requires a 386 or
  better processor") — they cannot boot the 286, so they were measured on the
  p65up5 Pentium board.
- **Machine-independent.** 5.0/6.22 re-run on the Pentium matched the ami286 to
  within ≤192 B (≤0.3% of the HMA), both reaching the ceiling (5.0 Pentium
  `kstart=0xC330`, 6.22 `0xC870`; deltas run both directions = RAM-dependent noise,
  2 MB vs 32 MB). So HMA layout is set by DOS+HIMEM, not the CPU — the Pentium
  7.0/7.1 figures are valid stand-ins for any machine.

**Conclusion (why HMA-carve is demoted, UMB-at-INIT preferred).** The engine is
`ENG_END = 0x31F4` = 12,788 B. It fits the free HMA only on MS-DOS 5.0/6.22, and
only barely — a ~1.5–2.6 KB margin that vanishes the moment `BUFFERS=` is raised.
It is 85 B too big for FreeDOS+HIMEMX (12,703 B free), and Win9x leaves just 576 B
with its kernel occupying the *top* of the HMA as well. So "allocate the HMA from
the start and leave DOS its known slice" is at best a razor-thin
MS-DOS-5.0/6.22-only fallback and is impossible elsewhere — confirming
**UMB-at-INIT** as the load-high strategy, with HMA execution a demoted option.

**BUFFERS sensitivity (the margin has no safe envelope).** _Measured 2026-06-22
06:01 CEST._ The free-HMA figures above use default `BUFFERS` (~15). DOS places
each ~528 B disk buffer in the HMA, so a buffer-heavy config collapses the free
space — re-running 5.0/6.22 with `BUFFERS=40`:

| Version | free @ default | free @ `BUFFERS=40` | Δ |
|---|---|---|---|
| MS-DOS 5.0 | `0x3C10` 15,376 B | `0x0820` **2,080 B** | −13,296 B |
| MS-DOS 6.22 | `0x3810` 14,352 B | `0x0420` **1,056 B** | −13,296 B |

Both lose exactly `0x33F0` = 13,296 B (~25 extra buffers × 528 B; all 40 still fit
in the HMA, so `pooltop` still reaches the ceiling). At `BUFFERS=40` the 12,788 B
engine misses by ~11 KB on *both* versions. Because `BUFFERS=` is the user's
`CONFIG.SYS` choice and not something a driver can constrain, the 286-only
HMA-carve has no reliable operating room even on its only two candidates —
reinforcing UMB-at-INIT.

## Harness notes

- `mem_size=2048` (not 4096): the AMI 286 memory test of 4 MB ran long enough
  that the post-POST "EXIT FOR BOOT" menu appeared *after* the headless
  Enter-injection window (qt_main.cpp dumps 2–14), so the guest never booted.
  2 MB finishes the mem test inside the window → the injection dismisses the
  menu → DOS boots.
- **Do NOT `rm -f nvr/*`.** A blank/half-written `ami286.nvr` (e.g. after a
  `kill -9`'d run) makes the AMI NEAT BIOS flag a keyboard error and halt at the
  `EXIT FOR BOOT` menu — which then ignores the injected Enter, so the guest is
  stuck forever. Keep a valid CMOS between runs (clear only `com1.txt`/`RESULT.TXT`).
  To repair a broken one headlessly, patch the standard CMOS: `0x0E=00` (diag OK),
  `0x10=40` (floppy A=1.44 MB), `0x14=21` (equip), `0x15/16=80 02` (640K base),
  `0x17/18=00 04` (1024K ext), zero `0x19–0x2D`, then checksum = `sum(0x10..0x2D)`
  big-endian at `0x2E/0x2F`. One clean FreeDOS boot then lets 86Box rewrite a
  fully-valid nvr.
- `fdd_host_buffering = 0` + per-line append-open/close in `xmscheck` make each
  result line hit the floppy image immediately, surviving a mid-run reset.
- `fdapm poweroff` no-ops on a 286 (no APM), so the run is bounded by a host
  timeout and killed; `RESULT.TXT` is already committed line-by-line.
- Build: `wmake xmscheck.exe` (Open Watcom 16-bit + NASM). The whole XMS/DMA/
  LOADALL stack compiles clean under `wcc -ms -0` and assembles under NASM.
