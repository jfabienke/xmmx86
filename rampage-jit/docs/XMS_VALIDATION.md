# XMMx86 emulator validation (86Box + QEMU)

_86Box runs: 2026-06-20 06:02 → 18:18 CEST · 86Box v6.0 (source build) ·
FreeDOS 1.3 · machine `ami286`, `mem_size=2048` (1 MB extended), `gfxcard=cga`,
headless (`offscreen`)._

_QEMU runs: 2026-06-20 17:44 + 18:20 CEST · qemu-system-i386 10.2.0 (TCG) ·
FreeDOS 1.3 · `-m 16` (15 MB extended) · headless — used for the 386 unreal-mode
path, since no 386 machine ROM is available for 86Box here (only `ami286`)._

Two complementary validations on the emulated 286:

1. **`xmscheck.exe`** — drives the XMMx86 engine **directly** (linked in) against
   real extended memory. Proves the engine logic.
2. **`xmsload.exe`** — exercises the **resident `XMMX86.SYS` driver** through the
   real **INT 2Fh** XMS interface (`DEVICE=XMMX86.SYS` in `CONFIG.SYS`). Proves
   the device-driver packaging + register trampoline end to end, exactly as a
   real DOS XMS client would see it.

Both write each line to `A:\RESULT.TXT` with an append-open/close (committed
immediately, so a fault/reset still leaves a trail). Config: `box_xms.cfg`.

## Result

```
XMMx86 on-hardware check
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

**The XMMx86 engine is functionally validated on a real 286 environment**, end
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

`DEVICE=XMMX86.SYS` loads at boot; `xmsload.exe` then detects and calls it
purely through the public XMS interface (INT 2Fh `4300h`/`4310h` + the far-call
entry point) — no engine linkage. This is the real packaging path.

```
XMMX86.SYS client check (via INT 2Fh)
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

**The resident `XMMX86.SYS` driver loads, is detected, and serves XMS through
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
- **Resident `XMMX86.SYS`** runs it through the real INT 2Fh dispatch (below).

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

## Load-high (#67): UMB-at-INIT implemented + made safe; positive demo env-blocked

_Status as of 2026-06-23 00:30 CEST. Mechanism + safety validated across two
emulators (86Box, QEMU); a serious UMA-claim safety bug found and fixed; a positive
HIGH-relocation demo remains environment-blocked (no free writable UMA at INIT).
The post-`DOS=HIGH` analysis below is unchanged (XMS-driver-INDEPENDENT — a
FreeDOS-1.3/286 shell bug, not XMMx86)._

**Architecture (built, see `build_loadhigh.sh`).** The driver is split into a
relocatable base-0 engine blob (`xmmeng.asm` + the C engine + movers, linked CODE/
ITEXT/DATA/BSS so the lazy `xms_driver_init` stays resident) and a low stub
(`xmmx86.asm`) that incbin's the blob plus an in-place reloc table. At DEVICE=
INIT the stub places the engine one of two ways:

- **`-dLOADHIGH` (opt-in):** `uma_find` verifies free UMA RAM (write/read/restore
  probe, **D000h–DFFFh**, each paragraph bracketed CLI/STI), copies the engine
  directly into a claimed UMB at offset 0 (no reloc, no INT 21h 48h — the manager
  owns the RAM), points the resident INT 2Fh trampoline at it, and reports a
  stub-only resident-end. DOS keeps only the stub; the engine lives in UMA. The
  ceiling is D000h–DFFFh (not –EFFFh): E000h–FFFFh is commonly the system-BIOS
  shadow — writable RAM but *in use* — see the safety fix below.
- **default (low):** relocate the engine in place via the reloc table and run it
  resident low. No conventional saving, but boots everywhere — so the *default*
  build never runs a destructive UMA probe at boot.

**Reloc table.** Derived by linking the engine at three bases (0/0x800/0x1000)
and recording every word that shifts by the base delta in *both* steps — 378
entries, complete coverage. Engine ~9490 B, `ENG_END`/DGROUP `0x338c`.

**De-risked + validated mechanism (committed earlier):** the relocatable engine
runs from an arbitrary offset and the in-place-relocated engine drives `DOS=HIGH`
(kernel buffers into the HMA) — i.e. relocation works and coexists with DOS in
the HMA.

**Validated this session (2026-06-23, 86Box + QEMU).**

- **`do_init`'s HIGH-path logic is correct.** A staged stub trace (emitting to
  port 80h *and* QEMU's debug port E9h via `-debugcon`, gated `-dLHTRACE`) shows
  the full sequence completing on QEMU: `uma_find` → blob copy → `eng_entry`
  repoint → INT 2Fh hook → resident-end set → return (markers `67 → 68 → 69 →
  6A → 6B`). The relocation step itself works.

- **Serious UMA-claim safety bug found + fixed.** The old scan ceiling (`–EFFFh`)
  made `uma_find` claim *writable-but-in-use* UMA. On QEMU/SeaBIOS, D000h–DFFFh is
  open bus (not writable) and the first writable 825-paragraph run is at **0xE800
  — the live system BIOS**; copying the engine over it hung the machine *after*
  INIT returned (the trace reaches `6B`, then FreeDOS wedges on the next BIOS call).
  Raw writability ≠ free. **Fix:** restrict the default scan to D000h–DFFFh
  (`UMA_HI=0E000h`), excluding the E000h–FFFFh system-BIOS region. Re-validated:
  the default `-dLOADHIGH` build now **boots clean on QEMU** (`uma_find`→0, LOW
  fallback, `XMSALLOC`/`XMSINFO` work) instead of hanging.

- **The old "no usable UMA" wall was imprecise — corrected.** Both dev machines
  *do* have writable UMA, but not *free + writable at INIT* in the safe window:
  - 86Box `ami286`/`p65up5`: D000h–EFFFh is **RO shadow at INIT** — a per-16K
    write/read probe at DEVICE-init shows every block non-writable, though
    `umascan` at AUTOEXEC reports it writable. A conventional-RAM sanity probe
    (2000h:0 → writable) confirms the probe itself is correct, and a guard-access
    variant (umascan-style) makes no difference. So `uma_find` correctly finds
    nothing → LOW fallback (no hang).
  - QEMU i440FX: D000h–DFFFh open bus; the only writable 825-run is the in-use
    BIOS at E800h (now excluded).
  Net: **no available emulator presents free, claimable, writable UMA at the moment
  a DOS device driver INITs**, so the relocation can't be positively demonstrated
  here — but the mechanism is logic-validated and now *safe* (it will never clobber
  the BIOS; it falls back to LOW whenever no free UMA is found).

- **Post-`DOS=HIGH` hang — NOT XMMx86 (unchanged).** HIMEM discriminator: MS-DOS
  6.22's HIMEM.SYS reproduces the identical FreeDOS-1.3 hang → it's FreeDOS's
  386-build FreeCOM faulting on the 286, not the XMS manager. Full analysis below.

- **Trace channels.** 86Box: ISA POST card logs each `out 80h` to stderr
  (`[POST80] XX`, flush-on-write). QEMU: `out 0E9h` → `-debugcon file:`. The stub
  emits to both (gated `-dLHTRACE`); since the stub is never relocated, this is
  immune to the engine-trace fragility noted for the relocatable blob.

**`55 AA` ROM-signature pre-check — DONE (#71, 2026-06-23).** `uma_find` now
detects an option-ROM header (`55 AA` on a 2 KB boundary) and skips the whole ROM
(length from the size byte × 512), so it never claims a *writable ROM shadow* (RAM
the BIOS copied a ROM into — passes the write/read probe but is in use). The check
is a non-destructive read, runs before the write probe, and is 8086-safe. Validated
on QEMU by pointing the scan at C000h: it detected + skipped the real video BIOS and
its extensions (`55 C0`, `55 CA`, `55 CB` trace) and booted clean; the default
D000h–DFFFh build still boots + serves XMS (no regression).

**DEVICE= option parsing — DONE (#72, 2026-06-23).** The stub parses its `DEVICE=`
command line (request packet `+0x12` far ptr) for `/CLAIM=lo-hi` (set the scan
window — e.g. widen to where E000h–EFFFh is genuinely free), `/EXCLUDE=lo-hi` (carve
a hole the scan skips), `/ADAPTERRAM=lo-hi` / `/ADAPTERROM=lo-hi` (declare a card's
window off-limits — aliases of EXCLUDE for the claimer), and `/VERIFY` (extra
write/read probe pass). Segments are 4 hex digits; parser is 8086-safe + init-only.
Validated on QEMU: `/CLAIM=C000-E000` moved the scan floor to C000 (it then detected
the video BIOS via #71), `/EXCLUDE=CA00-CC00` carved out the CA00–CBFF ROMs (skipped
before the ROM check fired), `/VERIFY` flag set — parse trace `50 C0 E0 CA CC 01`;
default (no options) still boots + serves XMS (no regression). The build-time
`-dUMA_LO=`/`-dUMA_HI=` overrides still set the defaults the runtime options start from.

**UMB provisioning — DONE (#74, 2026-06-24).** XMMx86 now actually hands out UMBs
(it previously inited the pool empty and never seeded it). `uma_find` records the
full claimable run's extent; the stub hands the engine the run *remainder* (after
the engine's slice) through a fixed boot-param header at engine offset 4/6 (a
stub↔engine ABI, like `eng_entry`@0); the engine's lazy init seeds `xms_umb_init`
with it. Validated end-to-end on QEMU via a seed-test hook (`-dUMBSEED_TEST`): a
real client (`XMSUMB`, through the resident INT 2Fh entry) requested and received a
UMB — `dx=FFFF`→`BL=B0`+`DX=20` (largest), `dx=20`→`bx=B800` granted, release ok.
Default (no claimable UMA at INIT) correctly returns `BL=B1` (no UMBs) — no
regression; engine-side seeding is also covered by the host suite. *Bug found+fixed:*
NASM emitted a 2-byte short `jmp` at the entry, so the boot header landed at the
wrong offset (3 not 4) and nothing seeded; an `align 4` pins it. The positive
REAL-UMA path (`uma_find` discovers a writable run → seeds the remainder) is the
same wiring, gated only on free writable UMA at INIT (the #73 hardware gate).

**TODO (positive demo):** a positive relocation demo (#73) on a rig that presents
genuinely-free writable UMA at INIT — real NEAT hardware with the 384K hole exposed
as DRAM, or a chipset the driver programs to enable free shadow — then promote
load-high from opt-in to auto-detect. See the QEMM386 RE (`qemm386/re/`) for the
reference classifier architecture (priority-predicate type map).

**POSITIVE DEMO: PASSED 2026-07-02 — via board-backed UMA (the QRAM trick).** The
"rig with free writable UMA" turned out to be mintable from the board itself: at
INIT, BEFORE `uma_find`, the stub runs the caching blob's new `CACHE_OFF_UMAPIN`
entry **in place in the load image** (delta-tracked relocation for base
`blob_cache`, so the final placement re-bases the same words). It detects the
board, counts pages (frame pokes, INIT-safe), **pins the top two pages into frame
windows 2+3** (a 32 KB writable-UMA claim at `frame_seg+0x800`), and returns
`(pool_pages<<16)|claim_seg`. `uma_find` then finds the claim naturally and the
existing HIGH path relocates the engine into it. The pool count travels
stub → engine boot header offset 12 (`boot_pin_pool`) → `cfg->pin_pool`, and SEED
uses it verbatim — it must NOT re-run the count walk (window 0's alias would write
signatures over the live engine). **Window discipline: windows 2+3 registers are
never written post-pin; window 0 remains the exclusive property of the count walk
and the Phase 4 windowed Move; window 1 stays free.**

Demo results on 86Box ami286 + ems5150 (`LHTRACE=1 CACHE=1 ./build_loadhigh.sh
LOADHIGH`): `xmshigh: HIGH — engine at D800:0000 (stub 0290 low)`; 0-ext profile
QueryFree 1920 KB (128 − 2 pinned = 126 pages − FreeCOM's 96 K swap) with the full
Phase-4 suite green; full-fat profile (+1 MB ext) QueryFree 2947 KB with mover-live,
spill, and Lock-migrate all green **while the engine executes from board RAM**.
Regressions: plain CACHE build behavior unchanged (pin inactive, 1952 KB); LOADHIGH
with no board falls back LOW cleanly. Boards that need the JIT map emitter
(AST/Kingston: `bd_map_io` returns 0) simply don't pin, by design.

**AUTO-DETECT PROMOTED (user decision, 2026-07-02).** The `%ifdef LOADHIGH` gates are
gone: every build now runs parse_opts + the board-UMA pre-pass (CACHE builds) +
`uma_find`, relocating high when a claim verifies and falling back LOW otherwise
(`jz .low`). Escape hatches: `/EXCLUDE=` windows, `/CLAIM=` override. New default
baseline 21400 B (was 20706; +694 B all in reclaimed `_ITEXT`). Regression matrix
green: default-no-board → LOW + fast suite; CACHE+board 0-ext → HIGH D800:0000,
1920 KB, all-pass; CACHE+board+ext → HIGH + spill + Lock-migrate all-pass. The demo
is emulated — the boot-time probe+pin on unknown REAL adapters is the residual risk;
real-NEAT validation remains the gold standard, and `/EXCLUDE=` is the field remedy.

**Init-code disposal — verified open, not pursued (2026-06-23).** The engine
inits *lazily* (first XMS call), so its `_ITEXT` (the `xms_*_init` functions,
~483 B) and the stub's INIT code (`do_init`/`uma_find` + reloc table, ~892 B) stay
resident — the default LOW build carries ~1.4 KB of spent init code. Tested whether
`xms_driver_init` can instead run at DEVICE-init (so the #66 copydown could reclaim
it): a stub variant that forces the lazy init during INIT (`-dINITTEST`, far-calls
Get Version) **boots clean and serves XMS post-boot on both QEMU/386 and the
ami286/286** — so INIT-time init is safe; the lazy gate is conservative (it only
needs to defer the LOADALL self-test, which is already separate). Reclamation was
*not* implemented, though: the engine `_ITEXT` (483 B) sits mid-blob and the
resident tail is end-of-BSS, a runtime-only gap absent from the raw bin — putting
it at the reclaimable tail would cost +3.7 KB of BSS zeros on disk or a full
compaction. Only the stub-side 892 B is cleanly reclaimable (relocate-to-low +
copydown), LOW-path only, and not worth the copydown risk on a working driver for
~6%. Recorded so a future maintainer knows INIT-time init is proven safe and the
copydown path is open if conventional footprint ever becomes critical.

## Post-`DOS=HIGH` hang: NOT XMMx86 — a FreeDOS-1.3/286 shell bug (2026-06-22)

The `DOS=HIGH` hang (wall #2) and a related no-DOS=HIGH crash are **independent of
the XMS manager**, so XMMx86 is exonerated. _This corrects an earlier section here
that blamed an XMMx86 A20-at-HMA-entry interaction._

**Discriminator (decisive).** On the *same* FreeDOS 1.3 image, substitute MS-DOS
6.22's HIMEM.SYS (286-capable) for `DEVICE=XMMX86.SYS` and re-run:

| Scenario | XMMx86 | MS-DOS HIMEM.SYS |
|---|---|---|
| `DOS=HIGH` | hang at "allocated 43 Diskbuffers in HMA" | **identical hang, identical point** |
| no `DOS=HIGH`, exec programs | FreeCOM `Invalid Opcode` | **same `Invalid Opcode`** |

Both failures reproduce on HIMEM ⇒ the XMS manager is not involved.

**Root cause.** FreeDOS 1.3's shell, **FreeCOM 0.85a (XMS_Swap, WATCOMC), is a 386
build**: it executes a 386-only instruction in its XMS-swap path and faults with
`Invalid Opcode` (INT 6) on the 286. The FreeDOS *kernel* is 286-clean enough to
reach the buffer message; the *shell* is what dies. Under `DOS=HIGH` the kernel and
its INT 6 vector live in the HMA, so the fault surfaces as a silent hang rather
than a printed message — which is what produced the earlier mis-attribution.

**The real positive signal (re-confirmed 2026-06-22):** MS-DOS 6.22 (286-clean
COMMAND.COM) + XMMx86 + `DOS=HIGH` boots clean to `A:\>` **and execs a child
program fine** — a child `.COM` wrote a sentinel and control returned, validating
program-exec while DOS lives in the HMA. (MS-DOS needs `SWITCHES=/N` as the first
CONFIG.SYS line under the headless harness, to skip the F5/F8 startup-key wait that
the auto-Enter injection trips — that was the *only* thing blocking the MS-DOS
boot; not a ROM/env/driver issue.) XMMx86's `DOS=HIGH` + program-exec path is sound
on its primary target; FreeDOS 1.3 simply cannot run on a 286 with its shipped 386
shell (an 8086/286 FreeCOM build would be needed for FreeDOS-on-286).

**What the earlier (superseded) A20 analysis got right vs wrong.** The FreeDOS
kernel really does vector interrupts into `0xFFFF:` and disable A20 on every exec
(`task.c`), and that *is* why the FreeCOM fault manifests as a hang rather than a
message under DOS=HIGH — but it is a *consequence* of the FreeCOM fault, not the
cause. Two code changes from that investigation stand on their own merits and are
kept: (1) `a20_apply` reverted to the `running_high()`-only guard — a trial "keep
A20 on while the HMA is allocated" guard **regressed MS-DOS** (its `05/06/05` A20
self-test needs Disable to actually disable); (2) `xms_emb_move` now brackets the
copy with Local Enable/Disable A20 (spec-compliant — Move must work regardless of
the caller's A20 state). Also confirmed sound: the LOADALL mover (its AX/ES/FLAGS
clobbers are masked by the `xms_entry` wrapper for resident clients) and the
`0Bh` Move (stub-trace: returns `AX=1`).

**XMSTools (third-party) validation.** Baron-von-Riedesel's XMSTools (JWasm-built)
are themselves **386-only** (pervasive 386 instructions), so they cannot run on the
ami286 — run under FreeDOS they also hit the FreeCOM `Invalid Opcode` (HIMEM
substitution confirmed it driver-independent). Run on the **p65up5 Pentium board
(386+)** with MS-DOS 6.22, they **PASS** against XMMx86: install check, Get Version
(`XMS 3.0`), `XMSALLOC` (handles 1/2), `XMSINFO` (size/lock/free-handles),
`XMSLOCK` (`physical address=100000`), `XMSULOCK`, `XMSHMA 1/0`, `XMSFREE` — all
`ok`, 0 reboots. This exercises the **unreal-mode mover** (386+); the 286 LOADALL
path stays covered by `xmscheck`.

**Super-functions implemented (#70, was the one conformant gap).** Earlier
`XMSINFO`'s `AH=8Eh` returned `BL=80h` (not implemented). The 32-bit super-XMS
family (`88h/89h/8Eh/8Fh`) is now implemented for 386+ — see the dedicated section
below. Re-run on the p65up5 board, `XMSINFO`'s `AH=8Eh` now **succeeds**:
`AH=8E, size(EDX): 64 kB, lock count (BH): 0, free handles (CX): 30` (matching the
`0Eh` values), alongside the still-working 16-bit `XMSALLOC`/`XMSINFO`/`XMSFREE`.

**Method note (reusable; corrected 2026-07-02).** To attribute a DOS-on-286 failure,
swap the XMS driver (XMMx86 ↔ MS-DOS HIMEM.SYS) on the same image — identical failure
⇒ not the driver. To trace runtime state, instrument the **resident stub**
(`xmmx86.asm`, knob is **`LHTRACE=1`** at build — there is no `STUBTRACE`), never the
relocatable engine via ad-hoc code (adding engine code perturbs the diff-derived reloc
table); gated `CACHE_TRACE` postcards in the blob C are fine
(`CACHE_XCFLAGS="-dCACHE_TRACE" CACHE=1 ./build_loadhigh.sh`). Trace stream:
`[POST80] XX` on 86Box stderr — **but only on the glabios/XT profile**; on `ami286`
no `[POST80]` appears even with `postcard_enabled=1` (the AT machine claims port 80h).
On 286 profiles use the **board-RAM stash** channel instead: write diagnostics into a
high board page the pool won't allocate (see `board_detect.c`/`cache_init.c`
CACHE_TRACE stashes) and read them back with `boardmap <board> dump`.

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

## 8088/8086 degenerate path (#69): validated on a real 8088 (GLaBIOS)

_Validated 2026-06-22 22:45 CEST · 86Box `glabios` (Intel 8088 @ 4.77 MHz, 640 KB,
CGA) · MS-DOS 6.22 (720 KB DD floppy) · `XMMX86.SYS` + `xmscheck`._

An 8088/8086 has 20 address lines and no A20 gate, so **nothing above 1 MB is
reachable** — no HMA, no extended-memory blocks. XMMx86 stays a real XMS manager
on such a machine but must advertise that limit **honestly**: UMB-only.

**Two fixes made this real, not just nominal:**

1. **Honest advertisement (`xms_core.c`).** `xms_driver_init` now gates the HMA
   and the entire EMB pool on the CPU-dispatched mover's actual >1 MB reach
   (`GXFER_F_OVER1MB`), *not* the BIOS/CMOS extended-size byte. On an 8086 the
   mover reports no >1 MB reach, so the driver claims no HMA and carves no EMB,
   regardless of what the size byte says.

2. **8086-fatal opcode removal (`xmmx86.asm`, `xmmeng.asm`).** A static audit
   found `PUSHA`/`POPA` (80186/286+ opcodes) on the resident INT 2Fh device
   handler and the engine entry — paths that run on *every* XMS interaction. A
   real 8088 has **no invalid-opcode trap**, so those would execute as garbage
   and crash. Replaced all four sites with 8086-safe explicit `push`/`pop` (the
   saved frame is bracketing-only, never read positionally). Host tests cannot
   catch this (the host is native); only the audit + on-8088 boot could.

**On-8088 result (`A:\RESULT.TXT`, GLaBIOS):**

```
CPU type      : 0 (0=8086/88, 2=286, 3=386+)     <- ck_cpu_type() == 0 on the 8088
Extended mem  : 65535 KB above 1 MB              <- garbage: XT has no INT 15h/88h, no RTC/CMOS
Mode          : 8088/8086 UMB-only (no HMA, no EMB)
  PASS  8086: no HMA advertised
  PASS  8086: HMA request refused
  PASS  8086: zero EMB free
  PASS  8086: EMB alloc refused
RESULT: 4 passed, 0 failed
```

The standout line is `Extended mem : 65535 KB`: the XT BIOS/CMOS reports a bogus
size (it has neither `INT 15h/88h` nor an RTC), yet the driver correctly
advertised **no EMB and no HMA** — exactly the case the `GXFER_F_OVER1MB` gate
exists for. `XMMX86.SYS` also loaded via `DEVICE=` and the machine booted clean
to AUTOEXEC, proving the device-init push/pop fix does not fault a real 8088.

**Validation coverage matrix.**

| Concern | Where validated |
|---|---|
| Honest advertisement logic (forced 8086 + 286 contrast) | host `test_xms_8086.c` (13 assertions) |
| `ck_cpu_type()==0` + UMB-only on real 8088 | GLaBIOS run above (4/4) |
| Device-init push/pop on a real 8088 (no crash) | GLaBIOS: driver loads, boots to AUTOEXEC |
| Engine-entry (`xms_entry`) push/pop preserves regs | 386+ XMSTools regression (real clients via the resident entry: alloc/info/lock/hma/free all `ok`) |
| Only `PUSHA`/`POPA` were 8086-fatal on the resident path | static opcode sweep of `xmmx86.asm`/`xmmeng.asm`/`xmscli.asm`/`ckhigh.asm` |

`xmscheck` itself gained an 8086 branch: it names the tier (`0=8086/88`) and asserts
the honest negatives instead of emitting spurious FAILs on the 286/386 EMB path.

## XMS 3.0 super-functions (#70): implemented for 386+, validated on the p65up5

_Validated 2026-06-22 23:05 CEST · 86Box `p65up5` (Pentium/386+) · MS-DOS 6.22 ·
`XMMX86.SYS` + Baron-von-Riedesel XMSTools `XMSINFO`._

`88h` (Query Any Free), `89h` (Allocate Any), `8Eh` (Get Any EMB Info), `8Fh`
(Reallocate Any) are the 32-bit analogues of `08h/09h/0Eh/0Fh`: sizes/addresses
ride in `EAX/EBX/ECX/EDX`, so a block (or the free total) can exceed the
65535-KB / 64-MB ceiling the 16-bit fields impose.

**Design — a separate 386+ path, the 16-bit path untouched.** The engine entry
detects the CPU once (8086-safe FLAGS probe at init → `g_is386`). On a 386+, an
`AH ∈ {88,89,8E,8F}` is routed to a parallel `.d32` block that marshals the full
`EAX/EBX/ECX/EDX` into a 32-bit register block and calls `xms_dispatch32`; the
results are marshalled back wide. Only those 4 stores + 4 loads use 386
operand-size ops (gated behind `g_is386`, so a 286/8086 never executes them — it
takes the unchanged 16-bit path, where these functions fall through to `BL=80h`).
The C dispatcher is plain 8086 code operating on the register block *in memory* —
the managers already keep KB sizes as 32-bit `unsigned long`, so the 16-bit
functions were merely truncating a value the super-functions now expose in full.

**Validation.**
- Host `test_xms_super.c` (15/15): drives `xms_dispatch32` over a 100,000-KB
  (~97 MB) pool — `88h` returns `EAX/EDX = 100000` (> 16-bit) and `ECX =
  (1024+100000)·1024`; `89h` allocates 70,000 KB (impossible via `09h`); `8Eh`
  returns `EDX = 70000`, `CX = free handles`; `8Fh` grows it to 80,000 KB.
- **On real 386 (p65up5):** `XMSINFO`'s `AH=8Eh` now succeeds end-to-end through
  the resident entry — `AH=8E, size(EDX): 64 kB, lock count (BH): 0, free handles
  (CX): 30`, matching the `0Eh` values. This exercises the new `.d32` 32-bit
  marshalling on real hardware; `88h/89h/8Fh` share that identical path.

## Tier-tailored multi-blob driver (#77): validated on all three CPU tiers

_Validated 2026-06-24 10:39 CEST · QEMU (386) + 86Box `ami286` (286) + `glabios`
(8088) · FreeDOS / MS-DOS 6.22 · `XMMX86.SYS` + `xmsprobe.com` (an INT 2Fh client
reporting to port 80h [86Box postcard] and 0xE9 [QEMU debugcon])._

**Design — one universal `.SYS`, the resident image tailored to the detected
CPU.** The driver carries three base-0 engine blobs (tier 0 = 8086 UMB-only,
tier 1 = 286 +EMB/HMA/LOADALL, tier 2 = 386 +super-fns/unreal), each compiled
`-dXMM_TIER=N`, plus a per-tier reloc table. At DEVICE= INIT the 8086-safe stub
detects the CPU (FLAGS probe) and places ONLY the matching blob: a **copy-down**
for LOW (relocate the source for the compact resident base, then forward-copy it
into place — driven from the resident `_TEXT` so the copy cannot clobber the
running init code), or copy-to-`UMB:0` for LOAD-HIGH. LOADALL is tier-1-only and
unreal tier-2-only (the 386 blob carries no LOADALL); `ck_cpu_type` was split into
`ckcpu.asm` so CPU detection is shared without dragging in the LOADALL mover. The
tier-0 engine is **4154 B (−66 % vs the 12098 B untiered build)** — the EMB handle
tables and all HMA/EMB/mover code drop out.

**Validation — the resident driver answered through the copied-down engine on
each generation.** `xmsprobe` emits `74 <tier>` (from the stub), then `E1 <inst>`
install-check, `E2 <verLo> <verHi> <hma>` GetVersion, `E4 <lf…> <tot…>` QueryFree,
`EE` done:
- **tier 0 (8088, `glabios`):** `74 00  E1 80  E2 00 03 00  E4 00  EE` — tier 0,
  installed, XMS 3.0, **no HMA, 0 KB free** (the honest 8086 UMB-only negatives).
  86Box logs port 80h on *change*, so QueryFree's four `00` bytes collapse to one;
  host `test_xms_tier0.c` independently asserts largest=0/total=0. Critically it
  **ran on a real (emulated) 8088 without crashing** — proof the stub + tier-0
  engine are genuinely 8086-safe (an errant 286+ opcode has no `#UD` trap there).
- **tier 1 (286, `ami286`):** `74 01  E1 80  E2 00 03 01  E4 00 04 00 04  EE` —
  tier 1, installed, XMS 3.0, HMA present, **1024 KB** free (the 2 MB machine's
  extended pool).
- **tier 2 (386, QEMU):** `74 02  …  E4 23 3b 23 3b  EE` — tier 2, installed, XMS
  3.0, HMA present, **15139 KB** free.
- Host: 21 suites green, incl. a 14-check tier-0 conformance (`test_xms_tier0.c`)
  proving the tailored 8086 dispatch's negatives match the full build exactly.

**Caveat.** All three were placed via the `.low` copy-down — no emulator profile
presents claimable UMA, so the LOAD-HIGH copy-to-`UMB` path is still unexercised
on a CPU (the same free-UMA hardware gate as #67/#73's positive demo).

## Resident footprint matrix (#77)

_Measured 2026-06-24 11:17 CEST · per-tier `xmmeng` maps + the multi-blob stub
map (`init_base` = 158 B resident `_TEXT`)._

Tier-tailoring **inverted** the driver's earlier footprint property: the resident
image used to be CPU-*independent* (one binary, same bytes on every CPU); it is
now CPU-*dependent* by design — each CPU keeps only its tier's blob resident.

**Resident bytes — CPU tier × placement:**

| CPU tier | LOW (conventional) | LOAD-HIGH (conventional) | engine in UMB |
|---|---|---|---|
| tier 0 (8088/8086) | **4,312** (~4.2 KB) | 158 | 4,154 |
| tier 1 (286)       | **11,514** (~11.2 KB) | 158 | 11,356 |
| tier 2 (386+)      | **11,640** (~11.4 KB) | 158 | 11,482 |
| _ref: untiered (post-#76)_ | _13,614_ | _118_ | _12,098_ |
| _ref: session start_       | _14,744_ | _118_ | _13,228_ |

`LOW = init_base (158 B stub) + tier ENG_END`. `LOAD-HIGH = 158 B stub resident,
engine in the UMB.`

**Composition (LOW):** resident stub `_TEXT` (158 B, all tiers: device header +
INT 2Fh handler + trampoline + `finalize_low`) + the selected tier's engine
blob. The init code, the reloc tables, and the other two blobs are reclaimed.
Two effects shrink the resident vs the old single-blob driver: (a) the copy-down
reclaims the init code + reloc table too (the old relocate-in-place kept them
resident, ~1.4 KB), and (b) per-tier elision — tier 0 sheds the EMB handle tables
+ all HMA/EMB/mover code; tier 2 sheds LOADALL.

**The 8088 conventional-LOW arc:** `14,744 → 13,614` (de-`int86`, #76) `→ 4,312`
(tier-0 tailoring + copy-down reclaim, #77) — **70.8 % smaller** than session
start; the 8088 no longer carries the ~7.9 KB of 286+ code + EMB tables it cannot
use.

**Disk cost of the inversion:** one universal `.SYS` is ~20.7 KB (LOW) / ~21.4 KB
(LOAD-HIGH) — it carries all three blobs, but only the selected one is ever
resident (the rest reclaimed at INIT). For a floppy/HDD-era driver this is a
non-issue; the runtime resident footprint is what dropped.

## RBIL cross-check: every interrupt/structure re-validated against the fixed MCP (2026-06-25 23:37 CEST)
_Re-ran the full INT/port/structure audit **through** the RBIL MCP server — this time
the fixed build (branch HEAD `bbfaa75`, run on an isolated `:3099`), backed by
`INTERRUP.LST` ground truth. The earlier audit had to fall back to `grep` because the
server returned non-canonical junk; the fixes (Q1 multi-variant, Q4 `find_tables`, Q5
register enrichment, Q14 clean fields, Q16 canonical table ranking — see
[`RBIL_MCP_QUIRKS.md`](RBIL_MCP_QUIRKS.md)) now make the lookups authoritative. **Zero
discrepancies.**_

**Interrupts we invoke — all resolve canonically:**

| Call | RBIL canonical entry | Contract |
|---|---|---|
| `2Fh/4300h` | XMS v2+ INSTALLATION CHECK | → AL=80h ✅ |
| `2Fh/4310h` | XMS v2+ GET DRIVER ADDRESS | → ES:BX entry (→#02749) ✅ |
| `21h/35h` | DOS GET INTERRUPT VECTOR | AL=int → ES:BX ✅ |
| `21h/25h` | DOS SET INTERRUPT VECTOR | AL=int, DS:DX=handler ✅ |
| `21h/31h` | DOS TERMINATE AND STAY RESIDENT | AL=code, DX=paras ✅ |
| `21h/09h` | DOS WRITE STRING | DS:DX → `$`-string ✅ |
| `21h/4Ch` | DOS EXIT (return code) | AL=code ✅ |
| `15h/88h` | SYSTEM GET EXTENDED MEMORY SIZE (286+) | AX=KB, **16 MB cap** ✅ |

Pre-fix, `4300h`/`4310h` returned the NEC PC-9800 / "Cloaking" variants and `15h/88h`
returned "Hunter-16" — the old Q1 bug would have *misled* this exact audit. Now each is
the canonical entry, with `25h` showing the defining `DS:DX` handler arg (Q5).

**Structures:**
- **Device-driver request header → table #02597** (43 clean fields, Q14 — no header-row
  artifact): `+02h` command, `+03h` WORD status confirmed; the INIT-command fields we
  write (`+0Eh/+10h` resident-end, `+12h/+14h` cmdline pointer) are the command-00h
  sub-layout (verified against the source).
- **Segment descriptor → table #00501** — our unreal-mode flat descriptor
  (`dw 0FFFFh,0000h ; db 00h,92h,0CFh,00h`) maps **byte-for-byte**: `+00h` limit-low
  `FFFF`; `+02h` base-low-24 `00 00 00`; `+05h` access `92h` (present/ring0/data-RW);
  `+06h` 386+ ext-access `CFh` (G=1, D/B=1, limit-hi=F → 4 GB); `+07h` base-hi `00h`. ✅

**The clever bits — LOADALL & unreal mode (CPU techniques, mostly outside RBIL's scope):**
- **LOADALL** appears exactly **once** in all 151 K lines of RBIL — and tellingly, inside
  the **INT 06h (invalid-opcode)** note: *"many 386 BIOSes emulate the 80286 undocumented
  LOADALL instruction which was removed from the 80386+."* That is RBIL's own
  confirmation of our tier split: `0F 05` is **286-only** and traps as INT 06h on a
  386+, so the LOADALL mover is tier-1 only (tier-2 uses unreal mode). No RBIL table to
  check the 102-byte buffer against — correct, it's an Intel CPU spec (our code cites
  86Box's `opLOADALL`); our offsets (MSW+06, FLAGS+18, IP+1A, segs+1E, caches+36) match.
- **Unreal mode**: **0** hits for "unreal" in RBIL. Closest documented analog is the
  **HugeRealMode Driver (INT 78h)** — same idea exposed as a TSR API. The interrupt-based
  alternative our movers *bypass* is **INT 15h/87h — SYSTEM COPY EXTENDED MEMORY**
  (CX ≤ 8000h words, ES:SI → GDT #00500); we replace that BIOS path with direct LOADALL /
  unreal transfers (no per-call BIOS overhead, arbitrary sizes), using a hand-built GDT
  whose descriptor conforms to #00501 (above).

**Verdict:** every external interface the driver touches matches RBIL; the MCP is now
trustworthy enough to be the primary reference rather than a fallback. Standing
enhancement (unchanged): `15h/88h` caps at 16 MB — a tier-2 host with >16 MB should
prefer `15h/E801h` or `15h/E820h`.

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
- **8088 profile (`/tmp/xmm286xt`, machine `glabios`).** GLaBIOS is an 8088 BIOS
  with no CMOS (`nvrmask=0`), so it takes floppy config straight from `86box.cfg`
  (no `nvr` quirk to fight). Its discrete XT FDC is **double-density only** — a
  1.44 MB (HD) image gives "Disk Boot Fail", which is period-correct (a real
  8088 couldn't read 1.44 MB either). Use a **720 KB** floppy (`fdd_01_type =
  35_2dd`).
- **Building a bootable 720 KB DOS floppy on the host** (no emulator/`SYS` dance,
  no AMI-CMOS B: drive needed): `mformat -f 720` **without** `-v` (a volume label
  becomes root entry 0 and the DOS boot sector then reports "Non-System disk"),
  graft the real MS-DOS boot code onto mformat's 720 KB BPB (keep bytes
  `0x00–0x02` JMP + `0x3E…` code from `msdos622.img`, keep `0x03–0x3D` BPB from
  mformat), then `mcopy` `IO.SYS`, `MSDOS.SYS`, `COMMAND.COM` **first/in order**
  (IO.SYS must be root entry 0 at cluster 2) before the driver/tools.
