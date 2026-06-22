# XMMX86 — one XMS manager, CPU-dispatched mover (the north star)

_Last updated: 2026-06-20 19:30 CEST_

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

The project/repo is **xmmx86** (the 286 is the floor that makes XMS meaningful).
The unified driver build is **XMMX86.SYS**; a 286-only build can ship as
**XMMX86.SYS**. The DOS device name stays `XMSXXXX0` regardless. (No repo
re-rename implied.)

## What's built vs what's next

Built and validated (host 281 tests; 86Box `xmscheck` 9/9):
- The entire shared surface — dispatcher, A20 (KBC/fast/NEAT, ref-counted), HMA,
  EMB (alloc/lock/move/realloc), UMB, the XDMABUF DMA allocator.
- The **286 LOADALL** buffer builder (byte-verified) + INT 15h/87h mover.
- `XMMX86.SYS` resident driver — builds, loads, is detected; a residual init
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

2. **HMA slack, via DOS's HMA sub-allocator** — DOS takes the HMA as one
   indivisible block: it calls our Request HMA (01h) with `DX≈FFFFh`, and
   `/HMAMIN` compares the *declared* `DX`, **not** real occupancy. DOS then
   populates only ~40–46 KB of the 65,520, but the remaining slack is
   **DOS-owned, not free**, and Request HMA cannot negotiate a smaller HMA — so
   we can neither carve a slice from under DOS nor count on DOS leaving the top
   alone. (My earlier "grant DOS `HMA − slice`" idea was wrong for this reason.)

   The documented way to use that slack is DOS's own HMA sub-allocator:
   **INT 2Fh AX=4A01h** (query free HMA → `BX` = free bytes, `ES:DI` = start) and
   **AX=4A02h** (allocate HMA bytes → `ES:DI`). "Measuring DOS HMA slack" *is*
   4A01h; we become a sub-allocation **client** of the HMA that DOS owns.

   The catch is **ordering**: 4A01/4A02 exist only *after* `DOS=HIGH`, which is
   *after* our `DEVICE=` load (DOS needs us loaded to go high). So HMA
   self-relocation can't run at device init — it must be a deferred second stage:
   a lazy relocate on the first post-boot XMS call, or a companion run from
   AUTOEXEC, that 4A02-allocates a slice and re-points the INT 2Fh hook + entry
   into it. A tiny low-memory A20-ensure trampoline stays resident (the handler
   runs from `FFFF:xxxx`). Prerequisite: the cold/hot split (#66).

   → UMB self-relocation (1) is the robust primary; HMA-via-4A02 is the elegant
   advanced option once the two-stage relocation exists.

## #67 implementation (revised 2026-06-20 19:30 CEST): init-time HMA relocation

Two findings revised the plan above:

1. **Lazy 4A02 relocation cannot free conventional memory.** A device driver's
   resident size is fixed when INIT returns; `4A01/4A02` only exist *after*
   `DOS=HIGH` (post-`DEVICE=`). So a post-boot relocation can re-point INT 2Fh
   into the HMA but the low engine is already locked in — the win is cosmetic.

2. **Relocate at INIT instead — we own the HMA then.** At `DEVICE=` time DOS has
   not requested the HMA yet (DOS goes high *after* all device loads), so XMMx86,
   the HMA provider, can place its engine in the HMA at init and report a tiny
   resident-end. This **precludes `DOS=HIGH`** (one 64 KB HMA, one tenant); XMMx86
   serves the HMA *below* its slice to XMS clients.

**The offset problem is solved by the linker, not runtime relocation.** HMA code
must run in segment `0xFFFF` at a nonzero base offset, which breaks the engine's
absolute (CS/DS-relative) offsets — *unless* the engine is built for that offset.
`wlink ... ORDER CLNAME CODE OFFSET=0xC000 CLNAME DATA CLNAME BSS` bases every
absolute offset at `0xC000` **and** emits no leading gap (the raw bin is just the
engine). Copy that blob to `0xFFFF:0xC000` and it runs verbatim — no relocation
table.

**Structure:**
- *Engine blob* (`xmmeng.bin`): `xms_entry` + dispatch + the C engine + state +
  stack, linked `OFFSET=0xC000`; `incbin`'d into the `.SYS`.
- *Low stub* (resident): device header; a tiny `int2f_handler` (4300h→`AL=80h`,
  4310h→`ES:BX`= the low `xms_entry` trampoline, else chain); an `xms_entry`
  trampoline (ensure A20, `jmp 0xFFFF:<engine xms_entry>`); `old_2f`.
- *Init* (`_ITEXT`, reclaimed): copy the blob to `0xFFFF:0xC000`, force A20 on,
  revector INT 2Fh to the low handler, report resident-end = end of the low stub
  → ~12 KB conventional freed.

**A20:** HMA-resident ⇒ A20 must stay on permanently (the manager cannot disable
the line it executes from), exactly like `DOS=HIGH`. XMS A20 *disable* becomes a
tracked no-op while relocated; the trampolines only ever *ensure* A20 on. The
HMA manager reserves `[0xC000, engine_end]` and hands out only the HMA below it.

**Mechanism hardware-proven (86Box ami286, 2026-06-20).** `hmablob.asm` (a tiny
engine linked `OFFSET=0xC000`) + `hmapoc.asm` (.COM loader: KBC A20-enable, copy
blob → `0xFFFF:0xC000`, far-call) confirms `0xC000`-based code runs correctly
from the HMA with no relocation: `HMA exec OK: AX=1234 BX=C000`. The remaining
work is the driver restructure (low stub + engine blob split, trampolines,
init-time copy/revector, HMA-slice reservation).
