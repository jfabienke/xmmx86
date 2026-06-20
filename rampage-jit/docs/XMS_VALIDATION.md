# XMM286 on-86Box validation

_Runs: 2026-06-20 06:02 + 16:04 CEST · 86Box v6.0 (source build) · FreeDOS 1.3 ·
machine `ami286`, `mem_size=2048` (1 MB extended), `gfxcard=cga`, headless
(`offscreen`)._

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
  SKIP  LOADALL (no LOADALL.GO; bring-up pending)
RESULT: 9 passed, 0 failed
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

## LOADALL fast path: bring-up pending

The 286 LOADALL round trip is **gated behind `A:\LOADALL.GO`** (absent by
default) because the bring-up-draft executor (`loadall.asm`) currently
triple-faults the 286 and resets it (the run stops exactly at
`LOADALL conv->ext ...`). The exact 286 LOADALL buffer layout
(descriptor-cache vs GDTR/IDTR formats), the SS:SP/resume handling, and NMI/IDTR
safety still need shaking out against the reference on 86Box. The portable
INT 15h/87h fallback covers the data path in the meantime, so the XMM is
functional without it; LOADALL remains the optional speed/ethos path (and the
shared core for the DMA packet primitives, #64).

## Harness notes

- `mem_size=2048` (not 4096): the AMI 286 memory test of 4 MB ran long enough
  that the post-POST "EXIT FOR BOOT" menu appeared *after* the headless
  Enter-injection window (qt_main.cpp dumps 2–14), so the guest never booted.
  2 MB finishes the mem test inside the window → the injection dismisses the
  menu → DOS boots. (Clearing `nvr/` each run avoids a CMOS-mismatch setup trap.)
- `fdd_host_buffering = 0` + per-line append-open/close in `xmscheck` make each
  result line hit the floppy image immediately, surviving a mid-run reset.
- `fdapm poweroff` no-ops on a 286 (no APM), so the run is bounded by a host
  timeout and killed; `RESULT.TXT` is already committed line-by-line.
- Build: `wmake xmscheck.exe` (Open Watcom 16-bit + NASM). The whole XMS/DMA/
  LOADALL stack compiles clean under `wcc -ms -0` and assembles under NASM.
