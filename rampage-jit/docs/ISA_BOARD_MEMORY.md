# ISA RAM-board memory integration — design note

_Status: **DESIGN / PROPOSAL — not implemented.** Captures the design discussion of
2026-06-26. Last updated: 2026-06-27 06:50 CEST._

How XMMx86 should integrate an ISA expansion RAM board (AST RAMpage!, Intel Above
Board, Lo-tech 2 MB EMS, PicoMEM, …) alongside motherboard extended memory, and in
particular how to **serve XMS out of board memory** — including the case where the
board is bank-switched (EMS-style) and not linearly addressable.

Today the board layer (`board.c`, `jit.c`, `rampage.h`, `driver.asm`) JITs board-specific
bank-switch sequences (byte-verified against REMM.SYS) but is **not wired into the XMS
provider** — the XMS path uses only the linear `EXTENDED` provider. This note designs
that bridge.

---

## 1. The question

In a machine with **both** motherboard extended memory **and** an ISA RAM board, can the
board serve XMS — and if it's a bank-switched EMS board, how? And can we keep the
hottest data on the faster motherboard RAM with an eviction model — does that need the
386 MMU?

Short answers: **yes**; via a page-pool + windowed-copy model (below); and **no** — the
eviction model is driven by the XMS API boundary, not hardware paging, so it works on the
286 (which has no paging unit at all).

---

## 2. Board personalities

ISA RAM boards differ by how their RAM can be **decoded**, set by jumpers or software:

- **EMS-only (bank-switched)** — RAM appears 16 KB at a time through a window (page
  frame) in the UMA, selected by a page-register write. Not linearly addressable.
  *(Lo-tech 2 MB EMS; Intel Above Board-PC in EMS mode.)*
- **Extended-configurable (linear)** — RAM decodes at a jumper/software-set base physical
  address above 1 MB; directly addressable like motherboard extended RAM.
- **Multi-mode / split** — can be configured as conventional backfill **and** EMS **and**
  extended, in user-chosen proportions. *(AST RAMpage! 286, Above Board-AT.)*
- **Software-configurable** — base/size/frame set by register writes, not jumpers.
  *(PicoMEM; to a degree the RAMpage!/Above Board setup software.)*

Personality decides the integration strategy; the CPU decides which personalities are
even usable (§4).

---

## 3. The two XMS access verbs decide everything

An XMS client reaches an extended-memory block (EMB) exactly two ways, and each is
mediated by the manager:

- **Move (0Bh)** — the client asks the manager to copy between `(handle:offset)`
  endpoints. The **call is the access**; the manager performs the copy and therefore sees
  every touch.
- **Lock (0Ch)** — returns a 32-bit **linear address**, stable until Unlock; the block is
  **pinned** (the manager may not relocate it while locked).

Two consequences that drive the whole design:

1. **You cannot Lock bank-switched RAM in place.** A locked block must expose a stable
   linear address; a bank-switched board only ever shows 16 KB, at a moving location. So a
   board-resident block can serve Move directly, but a Lock must first **migrate** it into
   linearly-addressable motherboard extended RAM (§8).
2. **The XMS spec already blesses relocation of *unlocked* blocks.** Lock/Unlock exist
   precisely so the manager may move unlocked blocks (that is how HIMEM compacts).
   Relocating an unlocked block to a different backing store — the board — is squarely
   within that freedom; no client can observe it.

---

## 4. The matrix: board personality × CPU tier

| Board personality | **8088/8086** (tier 0) | **286** (tier 1) | **386+** (tier 2) |
|---|---|---|---|
| **None** (motherboard only) | UMB-only; no EMB | Motherboard = 1 XMS extent; LOADALL mover | + super-fns; E801/E820 for >16 MB; unreal mover |
| **EMS-only, bank-switched** | EMS + conv-backfill + UMBs (its only roles) | EMS split, *or* **swap/cold tier behind XMS** | Same; unreal mover for the resident set |
| **Extended-configurable (linear)** | **Can't** be extended (no >1 MB bus) → advise EMS/backfill | **2nd XMS extent** (slow tier); multi-extent alloc; fast-first; LOADALL reaches it | Same; unreal; place base contiguous |
| **Multi-mode / split** | 8-bit variants only; EMS + backfill + UMB | Split: slow XMS extent **+** EMS, per workload; advise/auto-config | + super-fns; auto-config base contiguous + EMS frame in free UMA |
| **Software-configurable** | Auto-set to EMS + backfill/UMB | Auto-set extended base contiguous + EMS frame | Auto-set, full hierarchy |

### The 6 rules that generate the matrix
- **A — Extended (linear >1 MB) memory requires ≥286.** An 8088 has no address space (and
  no A20) above 1 MB, so a board there can only be EMS / conventional-backfill / UMB — all
  within 1 MB. (This is *why* tier-0 is "UMB-only" — forced, not chosen.)
- **B — EMS is universal.** Bank-switching a 16 KB UMA window is pure port-I/O + memcpy;
  identical on 8088/286/386.
- **C — The mover follows the CPU tier**, and board-extended RAM uses the *same* mover as
  motherboard extended: segmented sub-1 MB (8088) → LOADALL (286) → unreal (386+).
- **D — Swap/eviction-behind-XMS needs a fast tier to evict into** → ≥286, and only earns
  its keep for **EMS-only** boards; extended-configurable boards collapse to "a slow
  extent," no pager.
- **E — Physical fit is orthogonal:** 16-bit cards (RAMpage! 286, Above Board-AT) need a
  16-bit slot (≥286); 8-bit cards (Lo-tech, PicoMEM, Above Board-PC) fit everywhere. A
  cell can be logically valid yet physically impossible.
- **F — Recognize → inquire → diagnose → advise → auto-config is init-time on every tier;**
  what you *steer the board to* is gated by Rule A.

---

## 5. Discovery — recognizing the board and mapping memory

The jumper-set base means you can no longer assume "extended RAM is one contiguous run
from 1 MB." Worse, a dumb 286 BIOS reports only motherboard memory (`INT 15h/88h`,
contiguous-from-1 MB, 16 MB cap) — a board's extended RAM is often **invisible** to it.
So the manager must discover the real map.

### The capability ladder
1. **Recognize** the board — probe known page-register I/O ports for the expected
   write/read-back behavior + the option-ROM `55 AA`/signature scan (already done, #71).
2. **Inquire** its config — *board-dependent*: boards with a readable config/ID register
   report base/size/mode/frame directly; dumb jumpered boards reveal *type* by I/O/ROM
   signature and *placement* by probing the address space. Do both and **cross-check
   intent vs reality** — disagreement is a diagnosable fault.
3. **Diagnose** — contiguity (hole between motherboard top and board base?), overlap /
   aliasing, EMS-frame placement (in a free UMA region per the #74 scan?), A20 cleanliness.
4. **Advise** — emit board-specific jumper guidance from a per-board **jumper map** (data,
   sourced from manuals, confidence-tagged — wrong advice is worse than none).
5. **Auto-configure** — for software-configurable boards, just set the tier-optimal
   personality at INIT (extended base contiguous with motherboard + EMS frame in a free
   UMA window). Jumper-only boards stop at rung 4.

### Probing safety
Probing memory and I/O ports means writing where another device might decode. Apply the
existing discipline: only poke ports matching a strong signature; aliasing test (write A
at X, B one alias-period away, verify X unchanged); let the user bound/override with the
`/CLAIM` `/EXCLUDE` `/VERIFY` machinery (#72) plus a new `/BOARD=` hint; gate
auto-configuration behind a `/VERIFY` round-trip. Misidentifying a board and writing its
"config register" into a foreign device is the failure mode to design against.

### The map is multi-extent
The extended pool may be **disjoint extents** (e.g. motherboard 1–2 MB + board 3–5 MB with
a hole at 2–3 MB). On 386+ `INT 15h/E820h` yields a real map; on 286 you build it by
walk-and-test.

---

## 6. Multi-extent allocator + fast-first placement

The current EMB allocator is effectively single-extent (`g_pool_base` + one free-list
pair). Integrating a board requires:

- An **extent list** (`base, size, speed_class`), `speed_class ∈ {fast=motherboard,
  slow=ISA board}`.
- A free list that **does not span a hole**; the block mover resolves which extent a
  linear address falls in.
- **Honest QueryFree (08h):** "largest free block" = largest contiguous run *within one
  extent* (you cannot allocate a block larger than any single physical extent); total-free
  sums all extents.
- **Fast-first placement:** satisfy Alloc and (especially) Lock from the fast extent;
  spill overflow/cold to the slow extent.

For an **extended-configurable** board this is the *entire* integration — no pager. The
board is just a slower extent reached by the same mover; worst case is a slow Lock if a
block lives there.

---

## 7. The eviction model (no MMU required)

Goal: keep the hottest data on the faster motherboard RAM, evicting cold blocks to the
board. **This does not need the 386 MMU — and the 286 proves it** (the 286 has no paging
unit, yet the model works), because eviction is driven by the **XMS API boundary**, not by
hardware access detection.

### Why no MMU
A hardware pager needs page faults (detect a touch transparently) and accessed/dirty bits
(know what's hot). An XMS client never touches an EMB behind the manager's back:
- **Move** *is* the access event — the manager sees every touch for free.
- **Lock** pins the block by contract — it is never an eviction candidate, MMU or not.

So the only unobservable access — a client dereferencing a live linear pointer — happens
**only on locked blocks, which are already pinned in fast RAM**. The one case you can't
see is the one case already optimally placed. "Access" here means *XMS-API access*.

### The model (identical on 286 and 386+)
Per handle: `location` (fast/slow extent or board page list), `lock_count`,
`last_touch_tick`, `dirty`.
- **Alloc** → fast extent first; spill to board when fast is full.
- **Lock** → must be fast-resident. If on the board: evict the LRU *unlocked* fast handle
  out to the board (write-back via mover), copy this block in, pin it (`lock_count++`).
- **Unlock** → `lock_count--`; at zero it is an eviction candidate again.
- **Move** → serve in place, bump recency; optionally promote-on-touch so hot data drifts
  to fast RAM.
- **Evict trigger** = any Alloc/Lock/promote the fast extent can't satisfy → spill LRU
  unlocked handles to the board.

Every trigger point is an XMS call. The "swap I/O" is the existing mover — LOADALL (286) /
unreal (386+) for the extended side, windowed copy (§8) for an EMS board.

### No new CPU-mode machinery — the caching reuses what XMS already ships
Caching adds **zero** new CPU-mode dependency. It has two layers, and neither needs the MMU
or a protected-mode *environment* on the 286 or the 386+:

1. **Cache decisions** (hot/cold, when to migrate, what to pin) are **pure software** at the
   XMS-API boundary — no mode change at all. (This is the "the 286 proves it" point: the 286
   has no paging unit, yet the model works.)
2. **The relocation copies** reuse the **existing XMS mover** — the same code that already
   serves `Move` (0Bh):
   - **286 → LOADALL.** Not protected mode — the undocumented trick that loads segment-
     descriptor *caches* with >1 MB bases so **real-mode** code can `rep movs` to/from
     extended memory. No paging, no PE bit, no protected-mode environment.
   - **386+ → unreal.** A momentary `CR0.PE` flip to *load* a flat 4 GB-limit descriptor,
     then immediately back to real mode for the copy — a **setup touch of a few
     instructions, not a protected-mode environment, and no paging/MMU.**

| | MMU / paging? | Protected-mode environment? | New machinery? |
|---|---|---|---|
| Cache decisions | no | no | no (bookkeeping) |
| 286 relocation copy | no | no (LOADALL = real-mode trick) | no (existing mover) |
| 386 relocation copy | no | no (unreal; momentary PE flip to load a descriptor only) | no (existing mover) |

The cache layer sits *above* the mover, calling the same code to relocate a block that it
already calls to serve a Move. So XMS caching = **software bookkeeping + the mover the engine
already ships.** (The true page-fault-driven model that *would* need the MMU is the one
deliberately avoided — next.)

### The 386 MMU is available but off-limits
Transparent paging of live pointers would need the MMU, but you should **not** build it,
even on a 386: (1) XMS forbids relocating locked blocks — exactly the memory a live
pointer holds; (2) whatever runs on top — EMM386, a DPMI host, a DOS extender, Windows —
owns CR3/V86/paging; two things can't own paging, which is *why* HIMEM stays a dumb linear
allocator; (3) owning V86+paging means *becoming* EMM386/QEMM — a different, far larger
product, out of scope.

### Honest limits
- **Coarse granularity** — eviction is per *handle* (whole EMBs), recency updates at call
  boundaries, not per byte. Fine for bulk XMS clients (RAMDRIVE/SMARTDRV/extender backing).
- **Lock-heavy workloads defeat it** — if a client's locked set exceeds fast RAM, those
  blocks are all pinned; the next Lock honestly fails (`out of memory`). Inherent, correct.

---

## 8. Serving XMS from an EMS-only (bank-switched) board

Treat the board as what it is — **a pool of 16 KB pages reached through a UMA window** —
and never pretend it's linear. An EMB on the board = an ordered list of board page numbers.

### Move (0Bh) — the main path; works even on an 8088
The Move call is the access, so the manager controls the window. Walk the transfer in
≤16 KB chunks bounded by the page boundary; for each chunk **bank-switch the right board
page into the window, then `rep movs` between the window and the other endpoint.**

Example — Move 40 KB from conventional into a board EMB on pages [p0,p1,p2]:
```
map p0 → window;  rep movs 16 KB  conv → window
map p1 → window;  rep movs 16 KB  conv → window
map p2 → window;  rep movs  8 KB  conv → window
```
- **board ↔ conventional** — pure real-mode `rep movs` through the <1 MB window: **no A20,
  no mover, no protected-mode** → runs on an 8088.
- **board ↔ motherboard-extended** — window for the board side, **mover (LOADALL/unreal)
  for the extended side**, or stage through a conventional buffer.

A **Move-only EMB can live entirely on the board, on any CPU** — and Move is the bulk of
real XMS traffic.

### Lock (0Ch) — migrate, don't lock in place
No stable linear address exists for bank-switched RAM, so on Lock **migrate the block into
motherboard extended RAM** (window-copy its pages into a contiguous extended region via the
mover), return *that* address, and pin it. Needs a fast extended tier → **286+**. On an
8088 a board block can't be Locked, but an 8088 has no XMS-extended anyway (Rule A), so the
board there is EMS/UMB only and the question never arises.

### The window costs UMA
The 16 KB (or 64 KB LIM frame) window occupies UMA space that then **can't be a UMB** — so
serving XMS-from-board competes with UMB provisioning (#74) for the 640 K–1 MB region. The
UMA scan reserves a window region; software-configurable boards get their frame register
programmed there, jumpered boards have the frame honored with a conflict advisory. LIM 4.0
boards can map several windows at once (fewer bank-switches per Move) but they remain
<1 MB, so Lock still migrates.

### This is XMS-over-EMS-hardware, not an EMS API
The client sees pure XMS (`QueryFree`/`Alloc`/`Move`/`Lock`) and never learns the bytes
live behind a page register. We repurpose the board's bank-switch silicon as an XMS
backing store; we do **not** expose `INT 67h` expanded memory.

---

## 9. Fit in the XMMx86 architecture

- **Tier blobs (#77):** tier-0 lives entirely in the EMS/backfill/UMB column (Rule A) —
  the board contributes UMBs and (new) EMS, never XMS EMBs. Tier-1/2 add "board = slow
  extended extent" (multi-extent allocator + prober + fast-first); tier-2 adds the
  super-fn/>16 MB handling.
- **Init-time → free at runtime:** recognize/inquire/diagnose/advise/auto-config all run
  once at INIT and are **discarded by copydown (#66)** — board profiles, jumper maps, the
  prober, advisory text cost disk, not the precious resident footprint.
- **Reuses existing infrastructure:** ROM-sig scan (#71) + UMA scan (#74) for safe
  recognition and frame placement; the option parser (#72, `/CLAIM` `/EXCLUDE` `/VERIFY`)
  for bounding probes and a new `/BOARD=`; the board JIT (`jit.c`/`board.c`) for the
  bank-switch sequences; the movers (LOADALL/unreal) for the extended side.
- **Provider seam (`mm_provider`)** already models BOARD / CHIPSET / EXTENDED classes; this
  wires BOARD into the XMS provider as a backing extent rather than only an EMS emitter.

---

## 10. Tradeoffs & non-goals

- **Niche but real:** the eviction/tiering payoff is largest when motherboard RAM is the
  *small/fast* tier and the board is the *bulk/slow* tier — classic 286-with-RAMpage. If
  motherboard extended is already large, the board is just extra (slow) capacity.
- **The conventional alternative** (present the board as EMS for EMS-aware apps + motherboard
  as XMS) gets ~90 % of the benefit for ~5 % of the effort and no pager. The XMS-from-board
  path's unique value is serving **XMS-only** clients that would otherwise never touch the
  board.
- **Non-goals:** owning the 386 MMU / V86 (that is EMM386/QEMM territory); exposing an EMS
  `INT 67h` API; per-byte paging granularity.

---

## 11. Suggested phasing

1. **Multi-extent allocator + >1 MB prober** (extent list, hole/aliasing handling, honest
   QueryFree). Enables *extended-configurable* boards with no pager. Highest value, lowest
   risk. 286+.
2. **Board recognize + diagnose + advise** (rungs 1–4 of the ladder; per-board capability
   descriptor incl. jumper map). Init-only, all tiers.
3. **Fast-first placement + migrate-on-Lock** (the minimal eviction: Lock forces residency;
   no background LRU yet). 286+. **Implemented** (`xms_emb_lock`, gated `XMM_CACHE`): at the
   0→1 lock transition a wholly-slow block is copied into free fast RAM **iff** the SEED-time
   `g_board_speed_class` is SLOW/VERYSLOW (skip COMPARABLE/UNKNOWN). The free list is
   partitioned at the fast/slow boundary (`g_slow_base_kb`) so no block straddles. Phase-2
   policy refinement of §7: **migrate into free fast space if worthwhile; never evict an
   unlocked block, never fail** — a *linear* board's slow Lock is merely slow, so it succeeds
   at the slow address rather than failing OOM (§7's strict-residency/fail wording applies to
   the bank-switched board, Phase 4, and full-LRU, Phase 6).
4. **XMS-from-EMS-board** (page-pool + windowed Move; Lock via migrate). Wire BOARD into the
   XMS provider. Reserve the UMA window (interacts with #74).
5. **Auto-configure** software-configurable boards (rung 5).
6. **Full LRU eviction** (background, promote-on-touch) — only if measurement shows the
   locality justifies it over migrate-on-Lock.

Each phase is independently shippable and behind an option flag during bring-up, matching
the project's correctness-first posture.

---

## 12. Open questions

- Per-board capability descriptor schema (how to ID, config-register readable?, jumper map,
  software-configurable?) — and which boards to seed it with beyond the current JIT set.
- Speed-class calibration: is a static fast/slow tag enough, or measure board latency at
  INIT to decide whether tiering is even worthwhile on a given machine?
- Interaction with a co-resident EMM386/QEMM/DPMI host: detect and **stand down** the
  board-extended path when something else owns the MMU/V86?
- Window vs. multi-window LIM 4.0 mapping: is a single 16 KB window enough, or reserve the
  full 64 KB frame for throughput (more UMA cost vs. fewer bank-switches)?
