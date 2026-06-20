# XMMX86 — one XMS manager, CPU-dispatched mover (the north star)

_Last updated: 2026-06-20 11:00 CEST_

The target end-state: **one binary** that is a correct XMS manager across the
whole DOS-era x86 line, with the *only* per-CPU difference being the
extended-memory **mover** (and a couple of A20 fast-paths) — selected at init
from the detected CPU. This is the project's JIT-page-map thesis applied to the
memory manager itself: *emit/select the exact primitive the detected hardware
wants.*

Scope is **XMS proper** — HMA, A20, UMB, EMB. The V86 monitor / EMS emulation /
VCPI / DPMI scope that EMM386/QEMM added on 386s is explicitly a **separate
later phase** (it is a different, much larger project — a V86 monitor — not a
mover swap).

## Why one binary

- The shared surface is ~90% of the code: the INT 2Fh dispatcher, Get Version,
  HMA, A20 ref-counting, the UMB allocator, the EMB handle table/allocator, and
  the DMA-safe (XDMABUF) layer are all CPU-independent. Only the **mover** and a
  couple of A20 fast-paths differ.
- One binary, one test suite, one dispatcher — far less to maintain than three.
- The **cold/hot split** (#66) discards the init code of the *unused* tiers, so
  carrying all three movers costs almost nothing resident: only the selected
  mover stays.

## The three tiers (CPU-dispatched mover)

`ck_cpu_type()` (already implemented: 8086 / 286 / 386) picks the mover at init.
A single function pointer `g_xfer(dst_lin, src_lin, len)` backs both the EMB
`Move` (0Bh) and the DMA packet primitives.

| CPU | Mover | Notes |
|---|---|---|
| **8088/8086** | *(none)* — UMB-only, honest degrade | No path to >1 MB at all; EMB/HMA unsupported, advertised as such. A20/UMB still work. |
| **80286** | **286 LOADALL** (`0F 05`) + INT 15h/87h fallback | Current work. Loads the hidden descriptor base >1 MB; `rep movsw` in real mode. |
| **80386+** | **unreal-mode** `rep movsd` | The clean, *easier-than-LOADALL* path: a brief CR0.PE toggle loads a 4 GB-limit data segment; back in real mode the hidden limit persists, so 32-bit `ES:[EDI]` reaches anywhere. No undocumented opcode, no fixed 0x800 buffer, no CPU reset. |

INT 15h/87h remains the universal correctness-first fallback on any 286+.

### Why 386+ unreal mode is the showcase, and small

The 386 leaves protected mode by simply clearing `CR0.PE` (no keyboard-controller
reset, unlike the 286). So the setup is: `CLI`, `LGDT` a tiny GDT with one
4 GB-limit data descriptor, set `CR0.PE`, load a segment selector with it, clear
`CR0.PE`, restore the real-mode selectors *except the hidden 4 GB limit sticks*,
`STI`. Then `rep movsd` with 32-bit `ESI/EDI` moves between conventional and
extended at full width. A20 must be enabled for >1 MB (we own A20). It is less
code and less fragile than the 286 LOADALL buffer dance.

## On naming

The project/repo is **xmm286** (the 286 is the floor that makes XMS meaningful).
The unified driver build is **XMMX86.SYS**; a 286-only build can ship as
**XMM286.SYS**. The DOS device name stays `XMSXXXX0` regardless. (No repo
re-rename implied.)

## What's built vs what's next

Built and validated (host 281 tests; 86Box `xmscheck` 9/9):
- The entire shared surface — dispatcher, A20 (KBC/fast/NEAT, ref-counted), HMA,
  EMB (alloc/lock/move/realloc), UMB, the XDMABUF DMA allocator.
- The **286 LOADALL** buffer builder (byte-verified) + INT 15h/87h mover.
- `XMM286.SYS` resident driver — builds, loads, is detected; a residual init
  fault is under interactive debug (#65).

Next, in order:
1. Finish the 286 driver (#65 init crash; #66 cold/hot split; #67 load-high).
2. Add the **386+ unreal-mode mover** and make the mover a CPU-dispatched
   function pointer (#68) → the binary becomes XMMX86.
3. 8088 degenerate path: advertise UMB-only honestly (#69).

Deferred to a separate phase: anything V86 (EMS-on-386 emulation, VCPI/DPMI) —
that is an EMM386-class project, not part of XMMX86.

## Self-relocation target: UMB vs HMA slack (the elegant one)

Once the cold/hot split (#66) shrinks the resident, it can live outside
conventional memory. Two targets, increasing in elegance:

1. **A UMB it creates** — copy the resident up into a reclaimed UMB, re-point
   the INT 2Fh hook + entry, free the conventional block. Costs one UMB.

2. **HMA slack** — because *we are the HMA allocator* (we implement Request HMA,
   01h), we can reserve a small slice at the top of the HMA for our own resident
   and grant DOS `HMA − slice` (the inverse of `/HMAMIN`). `DOS=HIGH` rarely
   fills the whole 65,520-byte HMA — there is usually several KB of slack — so a
   few-KB resident fits in space that would otherwise be wasted, at **zero
   conventional and zero UMB** (UMBs stay fully available to other drivers).

   Mechanics:
   - **Ordering**: `DEVICE=XMM286.SYS` loads before `DOS=HIGH` takes effect (the
     natural order — DOS needs the XMM to go high). Reserve our slice at init;
     when DOS calls Request HMA, grant it `HMA − slice`, sized so DOS's appetite
     + our slice still fit.
   - **Real-mode execution from `FFFF:xxxx`** needs A20 on, so keep a tiny
     low-memory trampoline (ensure A20, far-jump to the HMA handler) — exactly
     what DOS does for its own high code; the dispatch+managers+data live in the
     HMA. The trampoline is a candidate to JIT-emit.
   - **Measure DOS's HMA appetite** and only self-host in HMA if the slice fits;
     otherwise fall back to a UMB, or stay low. Never break `DOS=HIGH` to save
     our own footprint.

   Prerequisite: the cold/hot split (#66) — the smaller the resident, the more
   readily it hides in HMA slack.
