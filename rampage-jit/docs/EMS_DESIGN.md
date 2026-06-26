# EMS (LIM expanded memory) provider design — all CPU generations

_Status: **DESIGN / PROPOSAL — not implemented.** Last updated: 2026-06-26 19:51 CEST._

A LIM EMS (INT 67h / EMM) provider for XMMx86 that spans 8088 → 286 → 386+, reusing the
existing board JIT, movers, UMA scan, and device-driver framework. Companion to
[`ISA_BOARD_MEMORY.md`](ISA_BOARD_MEMORY.md); this is the answer to "what can we do for the
8088?" — EMS is the 8088's native path to multi-MB memory, and XMMx86 already owns the hard
part (the byte-verified board bank-switch JIT).

> **Scope note.** Today XMMx86 is XMS-only; EMS is a declared non-goal. This document
> designs the provider *if that scope decision is revisited.* It deliberately stays out of
> the V86/paging EMM386/QEMM model (see §4.3).

---

## 1. Principles
- **All generations** — the EMS *API* is identical on every CPU; only the *backing source*
  is gated by hardware (§4).
- **Reuse, don't reinvent** — bank-switch JIT (`jit.c`/`board.c`), movers (LOADALL/unreal
  via `g_xfer`), UMA scan (#74), device-driver framework, A20 manager are all shared.
- **Optional + tier-tailored** — the EMM is a JIT-selected module, emitted only when a
  backing source exists **and** EMS is requested (`/EMS`). Zero resident cost otherwise,
  exactly like the tier blobs (#77).
- **No V86 monitor in the universal core** — owning paging/V86 is EMM386/QEMM territory and
  conflicts with any co-resident extender (§4.3, §8).

---

## 2. The EMS model (recap)
- A **page frame** (classically 64 KB in the UMA = four 16 KB *physical pages* / windows).
- Many 16 KB **logical pages** of expanded memory (LIM 4.0: up to 2048 = 32 MB).
- A client allocates a **handle** owning N logical pages, then **maps** logical pages into
  the physical windows and accesses them there. The EMM does the bank-switching.
- Discovery: the EMM installs a character device named **`EMMXXXX0`** and hooks **INT 67h**.

---

## 3. Architecture (three layers)

```
            INT 67h  +  device "EMMXXXX0"
                       │
   ┌───────────────────▼─────────────────────┐
   │ 3a. Front-end: INT 67h dispatcher        │  decode AH, validate, dispatch
   ├──────────────────────────────────────────┤
   │ 3b. Handle/page manager (backend-agnostic)│  handle table, page accounting,
   │     free-page bitmap, the 4-window map     │  frame-map state, save/restore map
   ├──────────────────────────────────────────┤
   │ 3c. Backend seam: ems_map(logical,window)  │
   │        ├─ board backend   (all gens)       │  → JIT bank-switch (O(1), hardware)
   │        └─ copy  backend   (286+)           │  → mover copy + dirty write-back
   └────────────────────────────────────────────┘
```

- **3a Front-end** — small asm INT 67h entry/trampoline + a C dispatcher, mirroring the
  existing XMS INT 2Fh path.
- **3b Handle/page manager** — pure bookkeeping, identical on every CPU/backend: handle
  table (handle → logical-page list, name, attributes), a free-page bitmap, the current
  logical→physical window map, and page-map save/restore (AH=47h/48h/4Eh).
- **3c Backend seam** — one function, `ems_map(logical_page, window)`, picked at INIT.

---

## 4. Backends by CPU generation

### 4.1 Board backend — *all generations (8088/286/386+)*
The board *is* the EMS hardware. `ems_map` = write the board's page register (the
bank-switch the JIT already emits). O(1), hardware-fast, and the **only** backend usable on
an 8088 (no >1 MB memory to copy from). This is the classic XT EMS card path.

### 4.2 Copy backend — *286+*
Backing pages live in **motherboard extended memory**; the page frame is real conventional/
UMA RAM. `ems_map(L → window P)`:
1. if window P holds a *dirty* logical page, copy it back to its extended home (mover);
2. copy logical page L from its extended home into window P (mover);
3. record P→L, clear dirty.

The client then accesses window P directly (it's <1 MB RAM). **No MMU** — the mover is
LOADALL (286) / unreal (386+). Cost: a map is up to two 16 KB copies (slower than hardware
or paging), so it favours map-and-stay access over rapid remapping. This is "EMS by
copying," the standard MMU-less 286 technique.

### 4.3 (Out of scope) V86/paging backend — 386+
The fast EMM386/QEMM model remaps the frame's *linear* addresses to different physical
pages via PTE rewrites in V86 mode — instant, no copy. **Deliberately excluded** from the
universal core: it requires owning CR3/V86, which collides with any co-resident extender/
DPMI host, and amounts to *becoming* EMM386 (a far larger product). Listed only as a
possible separate future component.

**Backend availability matrix:**

| | 8088/8086 | 286 | 386+ |
|---|---|---|---|
| board backend | ✅ (only option) | ✅ | ✅ |
| copy backend (extended) | ✗ (no >1 MB) | ✅ | ✅ |
| V86/paging | ✗ | ✗ | (out of scope) |

So **EMS works on every generation**; an 8088 needs a board, a 286+ can also synthesise EMS
from extended memory.

---

## 5. Function coverage

**EMS 3.2 core (target — sufficient for the vast majority of EMS software):**

| AH | Function | Notes |
|---|---|---|
| 40h | Get Manager Status | trivial |
| 41h | Get Page Frame Segment | from INIT placement |
| 42h | Get Page Count (total + free) | accounting |
| 43h | Allocate Pages → handle | handle mgr |
| 44h | Map Handle Page | **the hot path** → backend seam |
| 45h | Deallocate Pages | handle mgr |
| 46h | Get Version | trivial |
| 47h / 48h | Save / Restore Page Map | map-state snapshot |
| 4Bh / 4Ch / 4Dh | Handle count / handle pages / all-handle pages | accounting |
| 4Eh | Get/Set Page Map (00–03) | context switch (TSRs/multitaskers) |

**EMS 4.0 useful subset (recommended, not all of 4.0):**

| AH | Function | Why |
|---|---|---|
| 4Fh | Get/Set Partial Page Map | faster context switch |
| 50h | Map/Unmap Multiple Pages | common in 4.0 clients |
| 51h | Reallocate Pages | resize a handle |
| 53h / 54h | Handle name / directory | named handles |
| 57h | Move/Exchange Memory Region | bulk moves (uses the mover) |
| 58h | Get Mappable Physical Address Array | 4.0 clients query the frame |
| 5Ah | Allocate Raw/Standard Pages | 4.0 allocation |

(The rarely-used 4.0 alterable map-and-jump/call and alternate-map-register functions are
deferred.)

---

## 6. Page-frame placement & UMA interaction
The 64 KB frame (or a smaller window) must sit in the UMA (640 K–1 MB) and therefore
**competes with UMB provisioning (#74)** for that space. INIT reserves a frame region via
the existing UMA scan; software-configurable boards get their frame register programmed
there; jumpered boards have the frame honoured with a conflict advisory (the recognize→
configure ladder from `ISA_BOARD_MEMORY.md`). LIM 4.0 permits multiple/larger mappable
windows — more windows = fewer remaps — at proportionally more UMA cost.

---

## 7. Tier integration
- **tier 0 (8088):** front-end + handle/page mgr + **board backend only**, EMS 3.2. (No
  copy backend — no extended memory.) Emitted only if a board is present and `/EMS` given.
- **tier 1 (286):** + **copy backend** (LOADALL); EMS 3.2 (+optional 4.0 subset).
- **tier 2 (386+):** + copy backend (unreal); EMS 3.2 + 4.0 subset.
- All shared bookkeeping is identical; the JIT picks the backend(s) and elides EMS entirely
  when unprovisioned — same mechanism as the tier blobs (#77). INIT code (placement,
  backend select, device naming) is **copydown-discarded** (#66) → not resident.

---

## 8. Interop — stand down when something else owns memory
If an EMM is already present (EMM386/QEMM, an INT 67h already hooked) or a VCPI/DPMI host
owns V86/paging, XMMx86 must **not** double-provide EMS — detect at INIT and decline (don't
install the EMM device, leave INT 67h alone). Same defensive posture as the board-probe
safety (§ `ISA_BOARD_MEMORY.md`).

---

## 9. Size estimates (LOC + resident KB)

**Method.** Calibrated against the live engine: tier footprints (LOW) tier0 = 4,312 B,
tier1 = 11,514 B, tier2 = 11,640 B; the EMB+HMA+mover subsystem (tier1−tier0) = **7,202 B**
for ~950 LOC + handle data; module analogues `xms_emb.c` (320 LOC) and `xms_core.c`
(394 LOC). Empirical ratio ≈ **4.5–5.5 resident bytes / source LOC** (C-heavy, Open Watcom
small model, `-ms -0 -s`).

### Source LOC (new code)

| Component | LOC (est.) | Analogue |
|---|---|---|
| INT 67h front-end (asm entry + C dispatcher) | 250–350 | xms_core dispatch + INT 2Fh trampoline |
| Handle/page manager (table, bitmap, map state, save/restore) | 350–450 | xms_emb.c (320) |
| Board backend (glue over JIT) | 100–150 | mm_adapt_board |
| Copy backend (mover-driven map + dirty write-back) | 150–250 | gxfer.c (218) |
| **EMS 3.2 core subtotal** | **~900–1,200** | |
| EMS 4.0 useful subset (50h/51h/53h/57h/58h/5Ah/4Fh) | +350–550 | |
| **EMS 3.2 + 4.0 subset** | **~1,300–1,750** | |
| INIT (placement, backend select, device name) — *copydown-discarded* | +150–250 | reuses #74 scan |

### Resident footprint (delta when EMS is provisioned)

| Component | Resident (est.) |
|---|---|
| Front-end (asm entry ~0.2 KB + dispatcher ~2 KB) | ~2.0–2.3 KB |
| Handle/page manager (code ~2.3 KB + data: 256 B free-bitmap + ~0.5–0.9 KB handle table + map state) | ~3.0–3.5 KB |
| Board backend glue | ~0.4–0.7 KB |
| Copy backend (over existing mover) | ~0.6–1.0 KB |
| **EMS 3.2 core total (both backends)** | **~5–7 KB** |
| + EMS 4.0 useful subset | **+1.5–2.5 KB → ~7–9 KB** |
| tier-0 subset (board-only, 3.2, no copy backend, smaller page tables) | **~3.5–5 KB** |

*(Cross-check: ~1,300 LOC × ~4.8 B/LOC ≈ 6.2 KB — consistent with the ~5–7 KB component
sum.)*

### Combined XMS + EMS resident, by tier (LOW), **when EMS provisioned**

| Tier | XMS now | + EMS | **Combined** |
|---|---|---|---|
| tier 0 (8088, board EMS, 3.2) | 4,312 B | ~3.5–5 KB | **~8–9 KB** *(only if a board + `/EMS`)* |
| tier 1 (286, 3.2 [+4.0]) | 11,514 B | ~5–7 KB | **~16.5–18.5 KB** |
| tier 2 (386+, 3.2 + 4.0) | 11,640 B | ~6–8 KB | **~17.5–19.5 KB** |
| any tier, EMS **not** provisioned | — | **+0** | unchanged (module elided) |

**Notes on the numbers**
- These are **LOW (conventional)** figures. Loaded high, the resident *conventional* cost is
  just the 158 B stub regardless of tier (the engine sits in a UMB).
- Resident cost is **paid only when EMS is actually provisioned** (a board or extended +
  `/EMS`); the JIT elides the whole EMM otherwise, like the tier blobs.
- The biggest data wildcard is the page-ownership structure: a free-page **bitmap** (2048
  pages = 256 B) + extent-based per-handle page lists keeps data <1.5 KB; a naïve per-page
  owner array (2048 × 2 B = 4 KB) would blow that — the design assumes the compact form.

---

## 10. Phasing
1. **Front-end + handle/page manager + board backend, EMS 3.2** — makes a hardware EMS board
   work on *every* CPU including the 8088. Highest value for the 8088. (~900 LOC, ~5 KB.)
2. **Copy backend (286+)** — synthesise EMS from motherboard extended memory where there's no
   board. (+~200 LOC, +~0.8 KB.)
3. **EMS 4.0 useful subset** — broaden client compatibility. (+~450 LOC, +~2 KB.)
4. **Auto-config + interop stand-down** — frame placement on software-configurable boards;
   decline when another EMM/VCPI host is present.

Each phase is independently shippable behind `/EMS`, matching the project's correctness-first
posture. Phase 1 alone answers the original question: **it gives the 8088 a real reason to
have a RAM board.**
