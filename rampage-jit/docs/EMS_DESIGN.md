# EMS (LIM expanded memory) provider design — 8088-scoped

_Status: **IMPLEMENTATION IN PROGRESS** (`feat/ems-tier0`, task #78). Core landed + host-tested:
handle/page manager (`ems_core.c`), INT 67h dispatcher (`ems_dispatch`), board-JIT backend
(`ems_board.c`), INT 67h trampoline + EMMXXXX0 device (`ems67.asm`). Reports **EMS 4.0** with the
detection-safe subset — 58h mappable array, 50h map-multiple, 4Eh page-map, 53h/54h names, 57h
move/exchange (`ems_move.c`) — all over the `ems_conv` buffer seam. INIT seed logic
(`ems_provider.c`) and board recognition (`board_detect`, `slot_compat`/`bd_detect`) both landed.
**Build integration done**: EMS is its **own** base-0 blob (`eng_ems.bin`/`reloc_ems.bin`, own
DGROUP — *not* welded into the tier-0 XMS engine blob); `EMS=1 ./build_loadhigh.sh` builds it plus
the low stub `-dEMS`, while tiers 1/2 and the tier-0 XMS engine blob carry no EMS code at all. The
stub hooks INT 67h via the blob's fixed entry table (offset 0) and presents EMS only on tier 0 when
a board is found, renaming the header `EMMXXXX0`→`XMSXXXX0` otherwise. 171 EMS host checks + the
tier-0 EMS build gate green; full INT 67h surface RBIL-conformant (§3a). **Validated on 86Box**
(2026-06-28, glabios 8088 + `ems5150` card): card-present → EMM live, EMS 4.0, D000/128-page, with a
byte-verified board-JIT bank-switch; card-absent → blob reclaimed, header `XMSXXXX0`, XMS intact
(§4). Measured resident footprint: 4,560 B no-board / 15,184 B with board (a low-path resident-end
bug that bloated it to ~51 KB was found + fixed — §4). Remaining: accurate RAM-probe page sizing.
Last updated: 2026-06-28 14:08 CEST._

A LIM EMS (INT 67h / EMM) provider for XMMx86, **scoped to the 8088/8086 (tier 0)**, reusing
the existing board bank-switch JIT, the UMA scan, and the device-driver framework. Companion
to [`ISA_BOARD_MEMORY.md`](ISA_BOARD_MEMORY.md); this is the answer to "what can we do for the
8088?" — EMS is the 8088's native path to multi-MB memory, and XMMx86 already owns the hard
part (the byte-verified board bank-switch JIT).

> **Scope note.** Today XMMx86 is XMS-only; EMS is a declared non-goal. This document
> designs the provider *if that scope decision is revisited.* The 286+ generational analysis
> is retained in §10 as rationale and a **deferred extension**, not the build target.

---

## 0. Decided scope (three constraints)

1. **EMS is tier-0 (8088/8086) only.** XMS covers 286+; EMS is provided **only where it is the
   *sole* memory-expansion path** and where hardware bank-switching is best-in-class. The
   286+ backends (copy-on-map, EMS 4.0) are retained as a documented **deferred extension**
   (§10), not the build target. Consequence: the **tier-1/tier-2 blobs do not grow at all**.
2. **Boards must be 8-bit-slot-capable** — `slot_compat ∈ {BUS8, BUS16_FALLBACK}`. True 16-bit
   cards (`BUS16_ONLY`) are declined with an advisory (§6).
3. **EMS 3.2 core** (INT 67h AH=40h–4Eh) is the target API; the EMS 4.0 subset is part of the
   deferred extension.

**Why this is the right cut:** XMMx86's board-EMS is *best-in-class on an 8088* (hardware
bank-switching is the fastest possible there) and would be *second-rate on a 286+* (a slow
copy backend, or the V86/paging EMM386 model that's out of scope and conflicts with any
co-resident extender). Provide EMS where you win; decline where you'd lose. It also keeps the
per-CPU story clean — **EMS where it's the only option (8088), XMS everywhere it's possible
(286+)** — and confines all new code and risk to tier 0.

---

## 1. The EMS model (recap)
- A **page frame** (classically 64 KB in the UMA = four 16 KB *physical pages* / windows).
- Many 16 KB **logical pages** of expanded memory (a board holds up to its capacity, e.g.
  128 pages = 2 MB on a typical 8-bit XT card).
- A client allocates a **handle** owning N logical pages, then **maps** logical pages into the
  physical windows and accesses them there. The EMM does the bank-switching.
- Discovery: the EMM installs a character device named **`EMMXXXX0`** and hooks **INT 67h**.

---

## 2. Architecture (three layers)

```
            INT 67h  +  device "EMMXXXX0"
                       │
   ┌───────────────────▼─────────────────────┐
   │ 2a. Front-end: INT 67h dispatcher        │  decode AH, validate, dispatch
   ├──────────────────────────────────────────┤
   │ 2b. Handle/page manager (bookkeeping)     │  handle table, free-page bitmap,
   │     the 4-window map, save/restore map     │  page accounting
   ├──────────────────────────────────────────┤
   │ 2c. Board backend (the only tier-0 backend)│  ems_map(logical,window)
   │        → JIT bank-switch (O(1), hardware)  │  = write the board page register
   └────────────────────────────────────────────┘
```

- **2a Front-end** — a small asm INT 67h entry/trampoline + a C dispatcher, mirroring the
  existing XMS INT 2Fh path.
- **2b Handle/page manager** — pure bookkeeping: handle table (handle → logical-page list),
  a free-page bitmap, the current logical→physical window map, and page-map save/restore
  (AH=47h/48h/4Eh).
- **2c Board backend** — `ems_map(logical_page, window)` = write the board's page register
  (the bank-switch the JIT already emits). O(1), hardware-fast, and the **only** backend on
  an 8088 (no >1 MB memory exists to copy from — that's why EMS *requires* a board here).

### How access works on an 8088 (no movers, no mode tricks)
The page frame and windows are in the UMA (<1 MB), so the client reads/writes mapped pages
with **plain real-mode addressing**. A bulk move (e.g. a client copying into expanded memory)
is `rep movs` through the window after a bank-switch — **no A20, no LOADALL/unreal, no
protected mode.** EMS on tier 0 never touches the XMS mover stack.

### Hot-path performance (86Box PIT-timed, 4.77 MHz 8088, `ems5150`)
Two hot paths carry hand-tuned target code; both were measured (PIT ch0, 1 count = 4 CPU
cycles on this clock — see the bench note below), not just estimated:

- **`ems_conv` bulk-move primitive** (`ems_conv_asm.asm`, `rep movsw` + odd-tail `movsb`,
  replacing the old far byte loop): **5.57× faster** at the n=32 bounce-chunk size —
  4491 → 806 CPU cycles per 32-byte copy. The byte loop ran ~140 cyc/byte (per-iteration
  pointer recompute + far EA on a prefetch-starved 8088); the primed string op erases that.
  This is the bigger, unambiguous win.
- **44h map fast path** (`bd_map_io` + direct `outp`, skipping the JIT emit + indirect call
  when the board is a single-`OUT` family): **1.25× faster** — 1130 → 906 CPU cycles per map.
  Modest *by design*: both paths pay the same single ISA `OUT` to the bank register, and
  `bd_map_io`/`outp` are themselves real calls, so skipping `bd_synthesize_map`'s 10 byte-writes
  + the indirect call saves ~225 cyc, not a multiple. It is a **free** win — the emitter and
  `bd_map_io` are asserted byte-equivalent in `test_ems_board.c` — but it should not be oversold
  as the dominant cost on this path; the `OUT` itself is.

*Caveat: 86Box's 808x core is cycle-faithful (prefetch queue, bus, ISA wait states) but is an
emulator, not silicon — treat the figures as indicative. Verified via `wdis` that neither loop
was hoisted or dead-store-eliminated.*

---

## 3. Function coverage

**EMS 3.2 core (target — sufficient for the vast majority of 8088-era EMS software):**

| AH | Function | Notes |
|---|---|---|
| 40h | Get Manager Status | trivial |
| 41h | Get Page Frame Segment | from INIT placement |
| 42h | Get Page Count (total + free) | accounting |
| 43h | Allocate Pages → handle | handle mgr |
| 44h | Map Handle Page | **the hot path** → board backend |
| 45h | Deallocate Pages | handle mgr |
| 46h | Get Version | trivial |
| 47h / 48h | Save / Restore Page Map | map-state snapshot |
| 4Bh / 4Ch / 4Dh | Handle count / handle pages / all-handle pages | accounting (4Dh ES:DI fill done) |
| 4Eh | Get/Set Page Map (00–03) | context switch (TSRs) — done |

**EMS 4.0 subset added on tier-0** — we report **4.0** (`46h`) and cover the detection-safe surface
(see §3a; the map-anywhere extras `4Fh`/`51h`/`5Ah`/`55h`/`56h`/`59h`/`5Bh-5Dh` stay out):

| AH | Function | Notes |
|---|---|---|
| 50h | Map/Unmap Multiple Handle Pages | by page# / by segment; one call, loops the map |
| 53h | Get/Set Handle Name | 8-byte names; unique non-blank |
| 54h | Get Handle Directory | get-all / search / count |
| 57h | Move/Exchange Memory Region | manager-mediated, conv↔ems, the EMS analog of XMS Move |
| 58h | Get Mappable Physical Address Array | the 4 page-frame windows — how a 4.0 client sizes itself |

The **detection-safe EMS 4.0 subset** (50h map-multiple, 53h/54h handle names, 57h move/exchange,
58h mappable-phys, plus 4Eh page-map) is **implemented** — see the table below §3a. The remaining
map-anywhere 4.0 functions (51h reallocate, 5Ah raw pages, 4Fh partial map, 55h/56h, 59h, 5Bh-5Dh)
stay deferred (§10): they need hardware a 4-window XT board doesn't have, and a conformant 4.0
client never calls them once 58h reports the four mappable windows.

---

## 3a. RBIL conformance cross-check (implemented surface)

Every implemented INT 67h function was cross-checked against the Ralf Brown Interrupt List
(RBIL MCP, the fixed corpus) on **2026-06-27 10:13 CEST** — register conventions, status-code
sets, structures, and the device contract. The register marshalling, including every `ES:DI` /
`DS:SI` client buffer, is host-tested end-to-end in `test_ems_disp.c` (the buffers go through the
`ems_conv` seam — a far-pointer copy on target, the simulated address space on the host).

| AH | RBIL register contract | XMMx86 (`ems_dispatch`) | Verdict |
|---|---|---|---|
| 40h | →AH=status (00,80,81,84) | AH←`ems_status` (00/81) | ✅ exact |
| 41h | →AH=status, BX=frame seg | BX←frame seg, AH=00 | ✅ exact |
| 42h | →BX=unallocated, DX=total | BX←avail, DX←total | ✅ exact |
| 43h | BX=pages →AH=status, DX=handle (00,80,81,84,85,87,88,89) | BX→DX=handle; guards 89/87/88/85 | ✅ exact |
| 44h | AL=physical page (0-3), BX=logical (DX=handle) | AL=window, BX=logical, DX=handle; 8A/8B/83 | ✅ exact |
| 45h | DX=handle →AH=status (00,80,81,83,84,86) | DX→dealloc; 83 | ✅ exact |
| 46h | →AL=version (BCD) | AL←0x40 (4.0) | ✅ exact |
| 47h | DX=handle →status (00,80,81,83,84,8C-8E) | DX→save; 83/8D | ✅ exact |
| 48h | DX=handle →status (00,80,81,83,84,8E) | DX→restore; 83/8E | ✅ exact |
| 4Bh | →BX=handle count | BX←count, AH=00 | ✅ exact |
| 4Ch | DX=handle →BX=pages | DX→BX=pages; 83 | ✅ exact |
| 4Dh | ES:DI=buffer →BX=count, buffer←{handle,pages} 2-word entries | BX←count, ES:DI array filled | ✅ exact |
| 4Eh | AL=00 get ES:DI / 01 set DS:SI / 02 get+set / 03 size→AL | snapshot/restore `g_window`; 8 B | ✅ exact |
| 50h | AL=00 by-page / 01 by-seg; DX=handle,CX=count,DS:SI→#03649 | loop over map; 83/8A/8B/8F | ✅ exact |
| 53h | AL=00 DX,ES:DI←name / AL=01 DX,DS:SI→name; A1 dup | get/set name; 83/8F/A1 | ✅ exact |
| 54h | AL=00 ES:DI←dir(#03651),AL=cnt / 01 DS:SI→name,DX=h / 02 BX=total | dir/search/count; 8F/A0 | ✅ exact |
| 57h | AL=00 move/01 exch; DS:SI→18-byte req (#03653) | parse+`ems_move`; 92-98 | ✅ exact |
| 58h | AL=00 ES:DI←array(#03654),CX=cnt / 01 CX=cnt | 4 windows {seg,page#}; 8F | ✅ exact |

**Version: we report 4.0** (`46h`→`0x40`) and implement the **detection-safe 4.0 subset** a
4.0-aware client actually exercises: `58h` (the mappable-physical-address array — how the client
discovers what it may map), `50h` (map/unmap multiple), `4Eh` (page-map save/restore), and the
`53h`/`54h`/`57h` conveniences. The four `58h` entries are exactly our page-frame windows, so a
conformant 4.0 client maps only within them and behaves like 3.2 over the 4-window frame.

The map-**anywhere** 4.0 extras stay unimplemented (return `84h`): `4Fh` partial page map, `51h`
reallocate, `52h` handle attrs, `55h`/`56h` alter-map-and-jump/call, `59h` hardware info, `5Ah`
raw pages, `5Bh`–`5Dh`. None can be honoured on a 4-window XT board, and a conformant client never
needs them — it sizes itself from the `58h` array. (`5Ah` raw-vs-standard pages is the one a few
4.0 apps call instead of `43h`; add a `5Ah`→`43h` alias if such an app turns up.)

**Status codes** — all `EMS_ERR_*` in `ems.h` match RBIL `table_ems_function_status` plus each
function's `returns` set: 00/80/81/83/84/85/86/87/88/89/8A/8B/8C/8D/8E for 3.2, and the 4.0
move/name codes 92/93/95/96/97/98/A0/A1, each verified against the function that returns it.
**Structures** — `58h` array == #03654 (`{segment, page#}`), `50h` array == #03649 (`{logical or
FFFFh-to-unmap, physical}`), `57h` request == #03653, `54h` directory entry == #03651.
**Device contract** — `ems67.asm`'s `EMMXXXX0` header is byte-identical to RBIL DOS
device-driver-header table #01646 (`00h` DWORD next, `04h` WORD attrs, `06h`/`08h`
strategy/interrupt, `0Ah` 8-byte name), so the canonical probe (INT 67h vector → name at
`[seg:000Ah]`) finds `EMMXXXX0`.

The whole implemented INT 67h surface is RBIL-conformant; no tracked gaps remain on it.

---

## 4. Page-frame placement & UMA interaction
The 64 KB frame (or a smaller window) sits in the UMA (640 K–1 MB) and therefore **competes
with UMB provisioning (#74)** for that space. INIT reserves a frame region via the existing
UMA scan; software-configurable boards get their frame register programmed there; jumpered
boards have the frame honoured with a conflict advisory (the recognize→configure ladder from
`ISA_BOARD_MEMORY.md`).

**Build integration — a separate blob.** EMS is built as its **own** base-0 raw-bin blob
(`eng_ems.bin` + `reloc_ems.bin`) with its **own DGROUP** — it is *not* welded into the tier-0 XMS
engine blob. Why: Open Watcom keeps near data/BSS in DGROUP, so the EMS data/BSS cannot be
tail-ordered out of the XMS engine's DGROUP; only an independent DGROUP reclaims fully (so the
~6.6 KB stored / ~9.5 KB resident-equivalent reclaims cleanly when there is no board). The blob's
objects: `ems_core`, `ems_move`, `ems_conv`, `ems_board`, `ems_provider`, `board`, `jit`,
`board_detect`, `ck_io`, plus `ems67.asm` and `ems_head.asm`. `EMS=1 ./build_loadhigh.sh` builds
this separate blob and the low stub `-dEMS`; tiers 1/2 and the tier-0 XMS engine blob are
**unchanged** and carry no EMS code at all now. Measured: DGROUP `0x2978`, 6662 stored bytes. EMS
is optional at **three** independent gates — build (`EMS=1`), tier (tier-0 only), and **board** (a
recognized board present at INIT); all three must hold for EMS to be presented.

**Entry ABI (mirrors `xmmeng.asm`'s `eng_base`).** `ems_head.asm` is linked **first** so its entry
table sits at the blob base. Two fixed entries:
- offset **0** (`EMS_OFF_INT67`) — the INT 67h trampoline target: lazy seed-on-first-call (zero the
  blob BSS, call `ems_autostart(0)` once, preserving client regs) then fall through to
  `int67_handler`.
- offset **3** (`EMS_OFF_DETECT`) — the INIT detect entry: the stub far-calls it; it runs
  `bd_detect(0)` on the blob's private stack (no manager state touched) and returns AX = board
  pointer (0 = none).

`jmp strict near` forces the 3-byte `E9` form (NASM optimizes a plain forward `jmp near` to a
2-byte `EB` short jump), keeping these offsets deterministic.

**Resident presentation — the stub owns it** (`xmmx86.asm`, resident `_TEXT`). `do_init` records
the CPU tier; `ems_present` runs **only on tier 0**. It places the EMS blob right after the placed
XMS engine (LOW path: relocate + copy-down via `ems_reloc_copy`; UMB-high path: in the UMB, having
reserved `EMS_PARA` in the `uma_find` sizing), then far-calls the blob's DETECT entry (offset 3):
- **Board found (AX≠0):** set `ems_eng` = blob:`EMS_OFF_INT67`, hook INT 67h to a resident
  trampoline that `jmp far [cs:ems_eng]`, set `ems_kept=1`, keep the device header named
  `EMMXXXX0`. Resident-end includes the blob.
- **No board:** leave INT 67h unhooked, do **not** make the blob resident (the ~6.6 KB is
  reclaimed), and rename the device header `EMMXXXX0`→`XMSXXXX0` (patch `[cs:header+0Ah]='X'`,
  `[cs:header+0Ch]='S'`). The canonical EMS probe (INT 67h vector → name at `[seg:000Ah]`) then
  does **not** find an EMM; the one header serves XMS only.

Because XMS is detected via **INT 2Fh 4300h** (never a device name), one header cleanly serves both
managers — **no device chaining and no link-map offset extraction**.

**Board recognition — done.** `slot_compat_t {BUS8, BUS16_FALLBACK, BUS16_ONLY}` per descriptor;
`bd_slot_eligible` (tier-0 declines `BUS16_ONLY`); `bd_probe` (non-destructive window-0 round-trip
through the `io_read/write_byte` seam, gated on a descriptor `readable` flag); `bd_detect` walks a
candidate table (`ems5150t`, `lotech_2mb`, `picomem_ems`, `above_board_plus8`, `above_board_plus`,
`ast_rampage286`). `ems_autostart(tier)` = `bd_detect` then `ems_provider_init(bd, frame,
autosize_pages(bd))`, run lazily on the first INT 67h call. Caveat: write-only boards (the real
Lo-tech) and the AST family cannot be round-trip-probed (they need a memory-based probe — a noted
TODO), so `bd_probe` only confirms `readable` boards.

**Validated on 86Box (2026-06-28 08:45 CEST).** The `-dEMS` resident driver was exercised on the
**glabios 8088** profile (tier 0, MS-DOS 6.22, 720 KB floppy) against 86Box's **`ems5150`** card
(Micro Mainframe EMS-5150(T)) at base `0x208` / fixed `D000` frame / 2 MB, through a tiny INT 67h
client (`emsprobe.com`; postcard → stderr `[POST80]`). Both conditional paths pass end-to-end:

- **Card present:** EMM detected (`EMMXXXX0` at the INT 67h vector), Get Version → **`0x40` (EMS
  4.0)**, Get Frame Segment → **`D000`**, Get Page Count → **128 pages (2 MB)**, Allocate / Map /
  Deallocate all status `00`, and — the decisive check — a **bank-switch read-back**: map logical
  page 0 → window 0, write `AA`; map page 1, write `55`; remap page 0 reads back **`AA`**, remap
  page 1 reads back **`55`**. That exercises the whole resident path: INT 67h → `ems_dispatch` →
  `ems_provider` → board JIT → the live `ems5150` page register → physical RAM swapped under the
  `D000` window. (Postcard stream: `E0 01 E1 80 E2 00 E3 40 E4 00 E5 D0 E6 80 E7 00 E8 00 E9 00 EA
  00 EB AA EC 55 ED 00 EF`.)
- **Card absent:** no board found at INIT → the EMS blob is reclaimed, INT 67h left unhooked, the
  header renamed `EMMXXXX0`→`XMSXXXX0`; the client sees **no EMM** (INT 67h vector segment name is
  not `EMMXXXX0`) yet **XMS is still live** (INT 2Fh 4300h → `AL=80`). Stream: `E0 00 E1 80 EF`. One
  driver, EMS presented only when a board is there.

**Measured TSR footprint (`MEM /C`, 2026-06-28 09:35 CEST).** The resident `XMMX86` size on the
glabios 8088:

| Build / scenario | Resident | Note |
|---|---|---|
| default (no EMS) | **4,336 B** | XMS-only tier-0 baseline (#77) |
| `EMS=1`, **no board** | **4,560 B** | +224 B over default (the resident INT 67h trampolines) — EMS costs ~nothing when no board |
| `EMS=1`, **board present** | **15,184 B** | + the **10,624 B** EMS blob (`ENG_END_EMS` ≈ 0x2978) over the no-board case |

The board-present−absent delta (10,624 B) is the EMS blob, placed only when a board answers; the
no-board build returns to the XMS-only footprint. **Bug found + fixed during this measurement:** the
low-path resident-end math re-read `sel_engend` (and `ems_present` re-read it for the blob base)
*after* the engine copy-down had overwritten that `_ITEXT` word, so the `-dEMS` driver reported a
garbage break (~51 KB resident even with no board). Fixed by stashing the engine extent in a
resident `_TEXT` word (`r_engend`) before any copy and reading that post-placement. The default
(non-EMS) path was never affected — it reads `sel_engend` into a register *before* the copy.

**Still pending.** **Accurate RAM-probe page sizing** — the seed currently uses the descriptor's
declared capacity via `autosize_pages`, not a measured probe. (The UMB-high + EMS placement path
shares the same free-UMA hardware gate as #67/#73 and is unexercised on a CPU for the same reason.)

---

## 5. Interop — stand down when something else owns EMS
If an EMM is already present (INT 67h already hooked, an `EMMXXXX0` device installed) XMMx86
must **not** double-provide EMS — detect at INIT and decline (don't install the device, leave
INT 67h alone). Same defensive posture as the board-probe safety. (On an 8088 there is no
VCPI/DPMI/V86 host to worry about — that case only exists in the deferred 286+ extension.)

---

## 6. Board eligibility — the `slot_compat` model

EMS runs on tier 0, where the machine bus is physically 8-bit. So board support is gated by
whether a card works in an 8-bit slot, expressed as a per-profile attribute:

| `slot_compat` | Meaning | EMS-eligible? |
|---|---|---|
| `BUS8` | native 8-bit card (works in any slot) | ✅ |
| `BUS16_FALLBACK` | 16-bit card that detects the 8-bit slot and runs at 8-bit (incl. cards with an 8-bit-mode jumper) | ✅ |
| `BUS16_ONLY` | true 16-bit card; needs the AT bus | ❌ decline + advise |

### Key property: this is a recognition policy, not a data-path change
On an 8088 the bus **is** 8-bit, so the CPU talks to *any* card over 8 bits — native-8-bit or
16-bit-in-fallback alike. The transfer code (port-write bank-switch + real-mode `rep movs`) is
therefore **identical** regardless of `slot_compat`. The flag only drives two INIT decisions:
**acceptance** (drive this card or decline it) and **advisory** (what to tell the user). There
is **no data-path or footprint impact** from admitting `BUS16_FALLBACK` cards.

### Jumper-advisory synergy
For a 16-bit card with an **8-bit-mode jumper**, the recognize→diagnose→advise ladder can emit
*"this card supports 8-bit operation — set its 8-bit jumper (per the manual) to use it in your
XT,"* or, for software-configurable boards, set the mode itself.

### Caveats (honest)
- **`slot_compat` cannot be probed** — it is datasheet knowledge baked into each board profile.
  For a *recognized* card we know; for an **unknown** card we do not assume fallback (default:
  decline + advise).
- **Physical fit ≠ electrical fallback** — a 16-bit card may degrade electrically yet not
  mechanically fit a given XT slot (obstruction). Not software-detectable; the user's problem.
- **`/VERIFY` is the backstop** — a card that *claims* 8-bit compatibility but does not respond
  correctly over 8 bits fails the probe round-trip, so we decline rather than corrupt.

### Catalog
- **`BUS8` (clearly in):** Lo-tech 2 MB EMS, PicoMEM, Intel Above Board PC.
- **`BUS16_FALLBACK` (in *iff* the datasheet confirms 8-bit fallback/jumper):** populated from
  manuals, never guessed. The RAMpage! 286 and Above Board AT/Plus are AT-class (many required
  the 16-bit bus → likely `BUS16_ONLY`, staying on the 286+ XMS path); a specific unit with an
  8-bit jumper is re-admitted.

---

## 7. Size estimate (LOC + resident KB)

**Method.** Calibrated against the live engine: tier footprints (LOW) tier0 = 4,312 B,
tier1 = 11,514 B, tier2 = 11,640 B; the EMB+HMA+mover subsystem (tier1−tier0) = 7,202 B for
~950 LOC + handle data; analogues `xms_emb.c` (320 LOC) / `xms_core.c` (394 LOC). Empirical
ratio ≈ **4.5–5.5 resident bytes / source LOC** (C-heavy, Open Watcom small model `-ms -0 -s`).

### Source LOC (new code — the tier-0 build)

| Component | LOC (est.) | Analogue |
|---|---|---|
| INT 67h front-end (asm entry + C dispatcher) | 250–350 | xms_core dispatch + INT 2Fh trampoline |
| Handle/page manager (table, bitmap, map state, save/restore) | 350–450 | xms_emb.c (320) |
| Board backend (glue over the JIT) | 100–150 | mm_adapt_board |
| **EMS 3.2, tier-0, board-only — total** | **~700–950** | |
| INIT (placement, recognition incl. `slot_compat`, device name) — *copydown-discarded* | +150–250 | reuses #74 scan + #71 ROM-sig |

(No copy backend, no mover hookup, no EMS 4.0 — those are the deferred extension, §10.)

### Resident footprint (tier-0 delta, only when EMS is provisioned)

| Component | Resident (est.) |
|---|---|
| Front-end (asm entry ~0.2 KB + dispatcher ~1.8 KB) | ~1.8–2.1 KB |
| Handle/page manager (code ~1.8 KB + data: free-bitmap + handle table + map state ~0.5–0.9 KB) | ~2.3–2.7 KB |
| Board backend glue | ~0.3–0.6 KB |
| **EMS 3.2 tier-0 total** | **~3.5–4.5 KB** |

*(Cross-check: ~850 LOC × ~4.8 B/LOC ≈ 4.1 KB — consistent.)*

### Combined footprint, by tier (LOW)

| Tier | XMS now | + EMS | **Combined** |
|---|---|---|---|
| **tier 0** (8088, board EMS, 3.2) | 4,312 B | ~3.5–4.5 KB | **~8–9 KB** *(only if a board + `/EMS`)* |
| tier 1 (286) | 11,514 B | **+0** (EMS not built into tier 1) | **11,514 B (unchanged)** |
| tier 2 (386+) | 11,640 B | **+0** | **11,640 B (unchanged)** |
| tier 0, EMS **not** provisioned | 4,312 B | +0 (module elided) | **4,312 B (unchanged)** |

**Notes**
- These are **LOW (conventional)** figures. Loaded high, the resident *conventional* cost is
  just the 158 B stub (the engine sits in a UMB).
- Cost is paid **only** on a tier-0 machine with a board + `/EMS`; the JIT elides the EMM
  otherwise, like the tier blobs (#77). **No 286/386 build grows.**
- Data wildcard: a free-page **bitmap** (e.g. 128 pages = 16 B on a 2 MB XT card) + extent-
  based per-handle page lists keeps data small; a naïve per-page owner array would not.

---

## 8. Phasing (the decided scope)
1. **Front-end + handle/page manager + board backend, EMS 3.2, `slot_compat`-gated boards** —
   the whole deliverable. Makes an 8-bit (or 8-bit-fallback) EMS board work on an 8088. This
   is the answer to "give the XT a reason to have a RAM board." (~850 LOC, ~4 KB, tier 0 only.)
2. **Recognition/advisory polish** — `slot_compat` advisories, jumper guidance, interop
   stand-down. Init-only, copydown-discarded.

Each step ships behind `/EMS`, matching the project's correctness-first posture.

---

## 9. Open questions
- Seed `slot_compat` for which boards beyond Lo-tech / PicoMEM / Above Board PC? Source any
  `BUS16_FALLBACK` flags from datasheets.
- Frame size on tier 0: a full 64 KB LIM frame vs. a smaller window — UMA cost vs. fewer
  bank-switches on a memory-starved XT.
- Page-map context-switch (4Eh) depth needed by real 8088-era TSRs/multitaskers.

---

## 10. Deferred extension — 286+ EMS (retained analysis, **not** built)

Kept for rationale and in case the scope is widened later. **None of this is in the tier-0
build.**

The EMS *API* is identical on every CPU; only the *backing source* differs. Beyond the
board backend (all generations), two further backends exist in principle:

- **Copy backend (286+).** Backing pages live in motherboard extended memory; the page frame
  is real UMA RAM. `ems_map(L → window P)` copies the dirty occupant back to its extended home
  (mover) then copies L in (mover) — "EMS by copying," no MMU, LOADALL (286) / unreal (386+).
  Cost: up to two 16 KB copies per map. Slower than hardware bank-switching.
- **V86/paging backend (386+) — out of scope.** The fast EMM386/QEMM model (PTE remap in V86).
  Excluded: it requires owning CR3/V86, conflicts with any co-resident extender/DPMI host, and
  amounts to *becoming* EMM386.

**Backend availability (for reference):**

| | 8088/8086 | 286 | 386+ |
|---|---|---|---|
| board backend | ✅ (the tier-0 build) | ✅ | ✅ |
| copy backend (extended) | ✗ (no >1 MB) | deferred | deferred |
| V86/paging | ✗ | ✗ | out of scope |

**Why deferred, not shipped:** on a 286+ the copy backend is second-rate (slow) and the fast
path is EMM386's job; meanwhile the board's RAM on a 286+ is already usable as **XMS** (linear
extent, or windowed-Move per `ISA_BOARD_MEMORY.md`), and 286+ EMS-only software can run the
board's native EMM alongside XMMx86's XMS. So widening EMS to 286+ adds slow code and 386
interop risk for little gain — hence tier-0-only. If revisited, add ~+200 LOC/+0.8 KB for the
copy backend and ~+450 LOC/+2 KB for the EMS 4.0 subset, in the tier-1/2 blobs.
