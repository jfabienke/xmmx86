# XMMx86 — Compaction / Session-Handoff Prompt

_Status: **HANDOFF** (session-continuation prompt + durable lessons). Paste the top
half into a fresh Claude Code session to resume; the bottom half (Toolchain lessons,
RAM-board RE playbook) is reference we keep. Last updated: 2026-07-02 03:55 CEST ·
branch `feat/ems-tier0` · HEAD `a91b8d4`._

---

## 0. How to use this file

Paste §1–§5 into a new session to continue XMMx86 toward finalization. §6 (toolchain
lessons) and §7 (RAM-board RE playbook) are durable references — read them before
touching the build, an emulator run, or a new board.

---

## 1. What XMMx86 is (one paragraph)

XMMx86 is a **hardware-bypass XMS/EMS memory manager** — a **single** DOS driver
(`XMMX86.SYS`, built from `rampage-jit/xmmx86.asm`) that spans **three CPU tiers from
one binary**: tier-0 (8088/8086), tier-1 (286), tier-2 (386+). At INIT it JIT-composes
its resident image from only the modules the detected CPU needs (#77), and it places
**board-conditional, base-0 relocatable "blobs"** (EMS blob, CACHE blob) only when a
supported expansion board is detected — reclaiming them whole otherwise. Repo:
`/Users/johnfabienke/Development/xmmx86`; GitHub `jfabienke/xmmx86`; branch
`feat/ems-tier0`. (Renamed 2026-06-22 from XMM286 — some memory-note slugs still say
`xmm286`; read as XMMx86.)

## 2. Current state (as of HEAD `a91b8d4`, 2026-07-01)

**Committed & pushed** (recent, newest first):
- `c4735c9` — Phase 4 **inc 1**: windowed Move core (board↔conv, host)
- `a91b8d4` — 82C631 RE gates closed → Kingston KTM-16AT into `bd_detect`
- `61198b0` — boardmap: ems5150 (Micro Mainframe EMS-5150T) + `box_ems5150.cfg`
- `24d557e` — KTM-16AT register model RE'd → `EMIT_KINGSTON_C631`
- `7a78d28` — XMS RAM-board caching Phase 2: migrate-on-Lock (consumes `speed_class`)
- `ad507bf` — Kingston KTM-16AT (CHIPS 82C631) catalog + descriptors
- `3bd81de` — SEED-time latency calibration → `speed_class`
- (earlier) blob packaging, cross-blob ABI, extent probe, tiered EMB allocator

**Uncommitted — Phase 4 increments 2 + 3, host-verified, NOT committed:**
- `rampage-jit/xms_board_move.c` (M) — walk/seam gain `other_is_ext`; target ext path is an
  inc-4 placeholder (no engine symbols, keeps the blob linkable)
- `rampage-jit/xms_board.h` (M) — `other_is_ext` in the walk signature
- `rampage-jit/xms_emb.c` (M) — inc 2 board↔ext in `xms_emb_move` + Lock-migrate in
  `xms_emb_lock`; inc 3 fast-first spill in `xms_emb_alloc` (gate on `g_bfreen>0`)
- `rampage-jit/test_xms_emb.c` (M) — new `test_board_ext_migrate()` (board↔ext, Lock-migrate,
  no-fast-RAM 0xAD, board↔board deferred, spill); trimmed 2 inc-1-only assertions
- **All Phase 4 engine code remains host-only** (`#if !defined(__WATCOMC__)`).

**Verification status of increments 1–3 (all green):**
- Host: `XMS EMB host tests: 95 passed, 0 failed` (84 → 95, +11 for inc 2/3); all 27 suites 0 failed
- Default target: **byte-identical** (`xmmx86.sys` 20706 B, `ENG_END tier2=0x2cda`) — built + verified
  locally via the native Watcom toolchain (see §6.1a)
- CACHE target: links clean (`ENG_END_CACHE=0xc7a`, blob 3840 B, 27306 B) — unchanged by Phase 4

> **Build toolchain now available locally** — see §6.1a. Target builds are directly
> verifiable on this Mac (they were assumed byte-neutral before; now confirmed).

**Task tracker:** #92 (Phase 4 umbrella) in_progress; #93/#94/#95 (inc-1 subtasks) done;
#78 EMS provider + #79 caching in_progress; #73 load-high pending.

## 3. RESOLVED — Phase 4 blob architecture

**DECISION (user, 2026-07-01): fold Phase 4 into the existing CACHE blob — do NOT make a
separate blob.** Rationale: the reclaimable walk is only ~0.3 KB (see §4a footprint), and
the CACHE blob already links `board.c`+`bd_detect` and borrows `g_xfer`, so it hosts the
windowed Move near-free. Increment 4 therefore adds a `CACHE_OFF_MOVE`-style thunk +
`cache_board_move()` in the CACHE blob (per the plan). **Conceptual reframe:** the "CACHE
blob" is now the **tier-1/2 board blob** — at SEED it selects the path (linear extent →
#79 caching; bank-switched → Phase 4 windowed XMS). Keep the resident dispatch lean (§4a
shrink levers); the ~0.9 KB resident bookkeeping lands regardless of blob choice.

_History (for context; do not re-litigate):_ the question was own-blob vs CACHE-blob.
Facts that decided it:

**Facts that frame it:**
- The codebase **already duplicates** `board.c`/`jit.c`/`board_detect.c`/`bd_io.c` across
  the EMS blob (tier-0) and CACHE blob (tier-1/2) — so a 3rd blob duplicating them is
  consistent with convention, not a new sin.
- `#79 caching` (linear-extent board) and `Phase 4` (bank-switched board) are the **same
  tier (286+)** and **mutually exclusive per machine** (a board serves XMS either as a
  linear extent OR bank-switched, not both per boot).
- The CACHE blob **already links** `board.c`+`bd_detect` (for detection) and borrows the
  engine's `g_xfer` — so adding Phase 4's small (~100-line) windowed Move is cheap there;
  a separate blob re-erects all the head/reloc/ABI/thunk infrastructure.

**→ Next action for the resuming session:** the blob decision is made (above); increment 1
is still uncommitted — commit it when the user asks (per the standing rule).

## 4. Phase 4 roadmap (increments 2–5; plan at `~/.claude/plans/majestic-growing-comet.md`)

- **inc 2 — board↔ext + Lock-migrate:** same walk, ext direction — `g_xfer_copy_lin` for
  the ext side (A20-bracketed **only** because that endpoint is >1 MB); Lock =
  `extent_alloc` a fast linear extent → walk-copy board→ext → free board pages → flip
  `on_board=0`, return the linear address. Nearly free once the seam exists.
- **inc 3 — automatic fast-first spill:** `xms_emb_alloc` falls back to `board_alloc` when
  `extent_alloc` returns `EMB_NONE` (policy add, no mechanism change).
- **inc 4 — target integration (THE §3 decision applies here):** a `CACHE_OFF_MOVE`-style
  thunk entry; `*_board_move()` in the chosen blob; engine marshals
  `(page,within,other_lin,dir,len)` into `cache_cfg` + far-call; ext-side callback reuses
  the existing `cfg->copy` thunk. QEMU/86Box smoke.
- **inc 5 — UMA-window reservation (#74):** pass `frame_seg` to
  `xms_umb_setup_from_uma(excludes[])` so the frame is never handed out as a UMB; real
  board detection + `bd_count_pages` sizing of the page pool; board↔board staging if a
  real workload needs it.

## 4a. Phase 4 footprint (measured source + estimated target)

- **Today: 0 bytes in every shipping target** — all Phase 4 code is host-only; default
  target byte-identical (20706 B), CACHE target unaffected.
- **Source:** `xms_board_move.c` 80 code lines (~⅓ is host sim that never ships);
  `xms_emb.c` +188/−3; headers +20; `test_xms_emb.c` +70 (never ships).
- **Projected target when increment 4 ships** (estimate; not yet compilable to target):

  | Bucket | Est. | Reclaimable? |
  |---|---|---|
  | Reclaimable blob — walk + `xb_bank`/`xb_frame_copy` + marshalling (reuses `board.c` prims already in the blob) | **~0.25–0.35 KB** | ✅ whole, if no board |
  | Resident data — `on_board`+`board_page` 3 B × 128 handles (~0.4 KB) + `g_bfree[129]` pool (~0.5 KB) | **~0.9 KB** | ❌ |
  | Resident code — board dispatch (Move/Free/Lock/Query) + page-pool allocator | **~0.6–0.9 KB** | ❌ (lean-able) |
  | **Total in the CACHE/board build** | **~1.5–2 KB** | mixed |
  | Plain (no-`XMM_CACHE`) build | **0** | — |

- **Shrink levers** (resident is the number to watch, not the clever ~0.3 KB blob code):
  (a) trim `g_bfree` from 129 entries to the installed board-page count (~0.5 KB back);
  (b) pack handle fields 3 B → 2 B; (c) push the page-pool allocator into the reclaimable
  blob so only the branch stub stays resident. Aggressive → resident ~0.5–0.8 KB.

## 5. Standing constraints (durable — do not violate)

- **Commit/push ONLY when explicitly asked.** Never proactively.
- **Commit footer** ends exactly with:
  `Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>`
  `Claude-Session: https://claude.ai/code/session_01QnRrUXGgyeiSH9PxkfJLJM`
- **PR bodies** end with `🤖 Generated with [Claude Code](https://claude.com/claude-code)`.
- **Timestamp every markdown doc** with OS local date+time (`date "+%Y-%m-%d %H:%M %Z"`).
- **Use `tokei`** for LoC. **Check for existing files** before creating; never create docs
  proactively (this file was explicitly requested).
- **Do NOT disturb the user's `:3000` RBIL server.**
- **ALWAYS dispose of 86Box after use** — see §6.2. Never `pkill` the bare binary.
- **Copyrighted vendor binaries** (`artifacts/…`) stay out of git via `.gitignore`.
- Use the session **scratchpad** for temp files. **Spawn parallel agents.** Leverage
  **Gemini CLI** for design sparring / reviews.

---

# 6. TOOLCHAIN LESSONS LEARNED

The hard-won operational knowledge. Read before touching the build or an emulator.

## 6.1 Build system (Open Watcom + host cross-check)

- **Two build faces, always kept in lockstep:**
  1. **Target** — Open Watcom C/asm → `XMMX86.SYS`. `__WATCOMC__` is defined.
  2. **Host** — native `cc` compiles the *same* `.c` files with `__WATCOMC__` **undefined**,
     linking pure-C logic against simulation seams (`ck_io.c`, `gxfer.c` test model). This
     is where correctness is proven fast, without an emulator.
- **The guard discipline (memorize this):**
  - `#if !defined(__WATCOMC__)` = **host-only** — never enters ANY target build. (Phase 4
    increment 1 lives here → zero target cost.)
  - `#if !defined(__WATCOMC__) || defined(XMM_CACHE)` = **host + CACHE-blob target** — the
    code is in the CACHE blob build but not the default/engine build. (Phase 2 migrate
    code lives here.)
  - **Trap that bit us:** putting engine-side code under the *broad* guard makes the engine
    (built `-dXMM_CACHE`) reference a symbol that only lives in a **blob** TU → link error
    `E2028 <sym>_ is an undefined reference`. Fix = keep engine calls to blob-only code
    **host-only** until a thunk exists (that thunk IS increment 4). Rule of thumb: **the
    engine may only call blob code through a runtime-built thunk, never by direct symbol.**
- **Byte-identical is the regression gate.** After any change that shouldn't affect the
  default target, confirm `xmmx86.sys` is **byte-for-byte identical** (size + the
  `ENG_END tier2=0x….` marker printed by the build). A diff there means you leaked code
  into the resident image. This caught the increment-1 guard mistake immediately.
- **`host_test.sh` is the fast loop.** It has **several** independent XMS test link lines
  (`test_xms_core`, `_8086`, `_super`, `test_xms_emb`, …). When a `.c` gains a new
  dependency TU, **every** link line that pulls the changed `.c` must also gain the new TU
  — otherwise host link fails on the *other* tests, not the one you edited. (We add via a
  `replace_all` on the shared `…gxfer.c test_xms` fragment plus the one bespoke line.)
- **`-os` (optimize-for-space)** is on the engine C build (#75); watch that "cleanups"
  don't pull C-runtime helpers (we de-`int86`'d `ext_mem.c` (#76) precisely to drop the
  `_DoINTR_` runtime pull — resident bytes matter, every one).
- **`build_loadhigh.sh`** packages the blobs; the CACHE-blob link list is at ~`:161`
  (`cache_detect cache_seam cache_init board jit board_detect bd_io`), the EMS-blob list
  at ~`:120` (`ems_core ems_move ems_board ems_provider board jit board_detect bd_io`).

## 6.1a Native target toolchain (build XMMX86.SYS on this Mac)

A native arm64 Open Watcom v2 is installed — the DOS target builds locally, no VM. Watcom
is NOT on PATH and `build_loadhigh.sh` sets neither `WATCOM` nor `INCLUDE`, so prepend:
```sh
export WATCOM=/Users/johnfabienke/Development/macos-open-watcom/open-watcom-v2/rel
export PATH="$WATCOM/armo64:/opt/homebrew/bin:$PATH"   # armo64 = native arm64 wcc/wlink/wmake; nasm from brew
export INCLUDE="$WATCOM/h"                             # REQUIRED — else wcc E1055 "Unable to open 'stdint.h'"
```
- `./build_loadhigh.sh` → default target. **Byte-identical gate (re-based 2026-07-02 at
  the #73 auto-detect promotion — load-high is now compiled into EVERY build, runtime
  LOW fallback): 21400 B, sha256 prefix `a69c3c98d5f5b2b0`.** (Pre-promotion baseline
  was 20706 B / `ENG_END tier2=0x2cda`.)
- `CACHE=1 ./build_loadhigh.sh` → CACHE target: **50880 B, FIVE engines** (t0, t1, t1x,
  t2, t2x — the board axis of tier-tailoring, 2026-07-02: the stub runs the blob's
  I/O-only DETECT in-image before `select_tier` and composes plain vs board-flavored,
  so a board-less machine never carries the ~4 KB engine-side board seam). Plain
  tier ENG_ENDs = the default build's (0x2c5c/0x2cda); board-flavored
  `tier1x=0x3c40 tier2x=0x3cbe`; blob `ENG_END_CACHE=0x108c`, FULL 4882 B. Auto-high
  pins board pages as UMA (`cache_uma_pin`, window law W2/W3).
- `EMS=1 ./build_loadhigh.sh` → EMS target: 34148 B (`EMS_32=0x2344`, `EMS_40=0x2a3b`,
  FULL 11776; re-based 2026-07-02 with the EMS options). DEVICE= options:
  **`/EMS32`** forces lean-3.2 residency + level on a 4.0 board (CODE40 reclaimed,
  4.0 fns refused 84h; measured 13,648 B); **`/EMSHIGH`** pins the board's top page
  into frame window 3 and relocates the whole driver into it (measured **464 B**
  conventional; 3-window client frame via fn 58h, pool −1 page — BREAKS strict-3.2
  clients, opt-in only). They compose. The `LOADHIGH` arg is a no-op; `LHTRACE=1`
  env still gates the stub trace.
- Builds regenerate `build/board_frags.h` first (nasm + python3 sentinel pipeline,
  `docs/JIT_FRAGMENTS.md`). **Beware the overloaded output name:** every knob writes
  `xmmx86.sys` — after building EMS=1, rebuild `CACHE=1` before staging a 286-profile
  floppy, or you ship a tier-0-only driver to a 286 rig (cost one confused e2e run
  on 2026-07-02).

Compile/link only — 86Box (§6.2) is still needed for **runtime** board validation.

## 6.2 86Box discipline (the emulator that can actually validate boards)

- **ALWAYS dispose after use.** Headless 86Box **ignores SIGTERM**. Kill with
  `timeout -s KILL …` **and** a `pkill -9` **scoped to the VM profile path** — **never**
  `pkill` the bare `86Box` binary (you'll kill unrelated instances). This is a hard rule.
- **One scratch profile per test class, each its own PID/dir** (never the project dir):
  - `/tmp/xmm286vm` — the default 286 scratch profile (ami286 CMOS-fix needed to unstick
    boot; MS-DOS needs `SWITCHES=/N` under the harness).
  - `/tmp/xmm286p5` — Pentium `p65up5` profile for Win9x / 386 tests.
  - `/tmp/xmm286xt` — `glabios` 8088 profile for tier-0 (#69) tests (no CMOS; the DD-FDC
    needs a **720K** floppy — host-graft recipe is in the `xmm286-86box-isolation`
    memory note).
- **Postcard/debug trace → stderr** (POST-card port trace).
- **Boards 86Box actually emulates (via `src/device/isamem.c`):** `ems5150`
  (Micro Mainframe EMS-5150T), `lotechems` (Lo-tech), `iab` (Intel Above Board), `rampage`
  (AST RAMpage/**XT**). `rampage`+`iab` need `-DUSE_ISAMEM_RAMPAGE`/`-DUSE_ISAMEM_IAB` at
  86Box build time; `ems5150`+`lotechems` are always present. **All four are
  bank-switched; none is linear** — so #79's linear-extent caching path has *never* been
  exercised against an emulated board (real hardware is the remaining gap).
- **`box_*.cfg`** configs live in the repo; `boardmap.exe` is the headless probe harness
  (built via the 86Box boardmap harness, #89).

## 6.2a Driver telemetry recipe (proven 2026-07-02 — verify the channel BEFORE debugging)

- **Build knobs.** Stub trace: `LHTRACE=1 ./build_loadhigh.sh [LOADHIGH]` (there is NO
  `STUBTRACE` — old doc references are stale). Blob trace:
  `CACHE=1 CACHE_XCFLAGS="-dCACHE_TRACE" ./build_loadhigh.sh` (E5 calibration postcard,
  E6 break-page + E7 count postcards, and the board-RAM stashes below). Both knobs are
  off by default; default + plain-CACHE binaries are byte-identical with them off.
- **Channels by profile.** `[POST80] XX` on 86Box stderr works on the **glabios/XT**
  profile (proven 2026-06-28 with xmsprobe/emsprobe); it does **NOT** fire on `ami286`
  (tested 2026-07-02, `postcard_enabled=1` included — the AT machine claims port 80h).
  Port `0xE9` is QEMU debugcon only. On-change collapse: a POST capture drops repeated
  identical bytes — interleave markers (0xE0–0xEF) with data (< 0xE0), see
  `emsprobe.asm:12-34`.
- **286-profile channel: the board-RAM stash.** Where a board exists, write diagnostics
  into a HIGH board page the pool won't allocate (allocation is first-fit from page 0)
  and read them back post-mortem: `boardmap <board> dump` prints the first bytes of
  pages {0,1,121,122,123,126,127}. Stash format in the driver: `D1 A6 <p> <rb> <a0>`
  (walk break, board_detect.c) at offset 0; `D1 A7 <count lo> <count hi>` (seed count,
  cache_init.c) at offset 8. Board RAM is calloc'd per 86Box launch, so a stash is
  always from the current boot. This channel closed the "122 pages" puzzle in 3 boots.
- **Client channel.** `printf > RESULT.TXT` via the FDAUTO redirect, read back with
  `mtype -i fd.img ::/RESULT.TXT`. `boardmap <board> count` runs a verbose
  bd_count_pages clone (break page + rb/sp/a0, A20 off AND on).

## 6.3 QEMU is tier-2 only, and limited

- **No ISA RAM-board device exists for QEMU** (researched — 86Box/PCem are the only
  emulators with ISA EMS boards; PCem is 86Box's parent and *also* lacks a linear board).
  So QEMU **cannot** validate any board feature.
- **QEMU/TCG can't time calibration** — the #79 SEED-time latency calibration returns an
  honest `UNKNOWN` speed_class under TCG (no real cycle timing). Design calibration to
  degrade to UNKNOWN gracefully, never to a wrong class.
- QEMU's value: a fast **`.SYS` smoke harness** for tier-2 resident/load-high behavior
  (recipe in the `xmm286-ramboard-caching` memory note). Treat it as tier-2 sanity, not
  board validation.

## 6.4 The blob architecture pattern (how board-conditional features are shipped)

- A **blob** is a **base-0 relocatable module** with its own DGROUP, packaged separately,
  placed by the INIT stub **only when the relevant board is detected**, and **reclaimed
  whole** otherwise. This keeps board-specific code off every board-less machine.
- A blob **borrows the engine's `g_xfer` mover** through **stack-switching far thunks**
  built at runtime (the engine↔blob seam: e.g. `cache_drive_seed`, `cache_peek/poke`,
  `cache_copy`; cross-blob ABI = `cache_cfg` published at a fixed offset). **A blob never
  calls the engine by symbol — only through a thunk.** (See the §6.1 trap.)
- Two blobs exist today: **EMS blob** (tier-0 bank-switched EMS provider, #78) and **CACHE
  blob** (tier-1/2 linear-board slow-XMS-extent caching, #79). Phase 4 will add a
  bank-switched-XMS path — as a 3rd blob or folded into the CACHE blob (§3 decision).

## 6.5 Testing model gotchas

- **Host memory model:** `gxfer_test_mem()` = a flat `0x180000` array; `xms_host_conv()` =
  its base; `xms_host_ext()` = base + `g_pool_base*1024`.
- **Board side must NOT route through raw `g_xfer` on host** — `frame_seg<<4` would alias
  into low conventional memory. Route the board side through a dedicated `sim_board` array
  via the frame-copy seam (mirrors `ems_conv.c`'s `sim_board[16][16384]` pattern).
- **`base_kb=0` poison for board handles.** Six functions read `base_kb`/`size_kb` as
  linear KB; a board-backed EMB has no linear base. Poisoning `base_kb=0` + an explicit
  `on_board`/`board_page` + a fail-loud guard in `resolve()` turns a missed branch into a
  loud failure at conventional-0, not silent mid-pool corruption.

---

# 7. RAM-BOARD REVERSE-ENGINEERING PLAYBOOK

_"We need to do this more." This is the reusable process for modeling a new ISA
expanded/expansion-memory board. Grounded in what we did for Lo-tech, Above Board,
EMS-5150T, AST RAMpage 286, and the Kingston KTM-16AT / CHIPS 82C631._

## 7.1 The five classification axes (classify before you code)

Every board is pinned on five axes that map straight onto the code (catalog §1):

1. **EMS spec** advertised (3.0 / 3.2 / EEMS / 4.0) — most 4-window XT boards *advertise*
   4.0 but can only back a subset; we "report `0x40`, back the detection-safe surface."
2. **Bus width → tier.** 8-bit = tier-0 board-EMS in scope; 16-bit = tier-1/2 (XMS, or the
   bank-switched-XMS Phase 4 path).
3. **`slot_compat`** — `BUS8` / `BUS16_FALLBACK` / `BUS16_ONLY`. The tier-0 gate declines a
   `BUS16_ONLY` card on an 8-bit slot (and advises the user).
4. **Emitter family** — how the bank-switch primitive is synthesized (§7.2).
5. **Validation tier** — `host-model` (behind the I/O seam) / `86Box` (end-to-end) /
   `real-iron` (physical only).

## 7.2 The emitter families (the register-model taxonomy)

A board's `board_descriptor_t` (`board.h`) picks one `emitter_family_t`. Adding a board is
**mostly descriptor + probe work, not new emitter work** — the whole period catalog
reduces to a handful of families:

| Family | Port encoding | Map value | Unmap | Notes |
|---|---|---|---|---|
| **`EMIT_CONSECUTIVE`** | `port = base + W` (W=window 0..3) | raw page byte | write `0xFF` (page out of range) | Lo-tech, PicoMEM, most simple XT boards. Single-OUT "fast". |
| **`EMIT_HIGH_OFFSET`** | `port = base \| (W<<14)`; even port = page reg | `page \| 0x80` (bit7=enable) | write `0x00` (bit7 clear) | Intel Above Board family, EMS-5150T, RAMpage/**XT**. 7-bit page (max 127). Single-OUT "fast". |
| **`EMIT_AST_RAMPAGE`** | absolute-UMA window `window = seg>>10`; 9-bit page | page + per-map **commit** at `base\|0x4001` | — | AST RAMpage **286**. Hardest family. Golden-vector only. |
| **`EMIT_KINGSTON_C631`** | 3-port: `base+2`=logical-map-reg select (`&0x3F`), `base+3`=page-low, `base+4`=page-high&control (`&0x83`) | select W then write page-lo/hi | page **`0x3FF`** (base+3←0xFF, base+4←0x03) | Kingston KTM-16AT / CHIPS 82C631. JIT-synthesized (not single-OUT). max_page 1023. |
| `EMIT_INDEX_DATA` | index port selects W, data port = page | — | — | **TODO / not yet modeled.** |

- **"Fast" (single-OUT) families** (`EMIT_CONSECUTIVE` no-commit, `EMIT_HIGH_OFFSET`) get a
  `bd_map_io()` fast path: fills `port`/`val` for one `OUT DX,AL`, skipping the JIT
  round-trip. **Everything else** (AST, Kingston) returns 0 from `bd_map_io` and **must
  fall back** to `bd_synthesize_map()` (JIT-built primitive) — the caller has to honor that
  fallback (`ems_board.c` does).
- **IF-preserving bank writes**: the direct path uses `pushf/cli/out dx,al/popf`
  (`xb_out`/`ems_bank_out`) so a bank switch can't be torn by an interrupt.
- **`commit_model_t`**: `COMMIT_NONE` (Lo-tech), `COMMIT_ENABLE_ONCE` (smbaker: `OUT
  base+4,1` at init), `COMMIT_PER_MAP` (AST: `OUT base|0x4001,1` after every map).
- **Since 2026-07-02 the family encodings are NASM fragment templates, not hand-encoded
  C** (`frag/` + `tools/mkfrag.py` sentinel pipeline → `build/board_frags.h` →
  `frag_synthesize` in board.c; see `docs/JIT_FRAGMENTS.md`). **Adding a board is now:
  descriptor + probe (+ if the register sequence is genuinely new: one template file,
  one FRAGS/ROLES line in mkfrag.py, the VID_* value cases, goldens in
  test_frag_parity.c).** `boardmap <board> frags` prints the emitted primitives
  on-target during an RE.

## 7.3 Detection & probe methodology (`board_detect.c`)

**All probing goes through the `io_read_byte`/`io_write_byte` seam** so it is host-testable
against a simulated board (`ck_io.c` `cksim_*`). Probing is **INIT-only** (reclaimed code),
**non-destructive** (leaves window 0 unmapped on exit).

- **Readable single-register families** (`EMIT_CONSECUTIVE`/`EMIT_HIGH_OFFSET`, `readable=1`):
  `bd_probe()` round-trips **two distinct in-range pages** (`0x01`, `0x02`) through the
  window-0 page register and matches **both** read-backs as `page|0x80`. Writing two
  distinct values and matching both rejects a **floating bus** (always `0xFF`) and **stuck
  lines**. Then it writes `unmap_value` to leave window 0 unmapped.
- **Write-only / AST families** (`readable=0`): the round-trip probe can't see them; they'd
  need a **memory-based probe** (write a page, map the frame, read back through the UMA
  aperture) — a later refinement. Our emulated validation target (EMS-5150T) is readable.
- **Bespoke probes for multi-port families:** `EMIT_KINGSTON_C631` gets `bd_probe_kingston()`
  — modeled on the driver's own register test: **enable the mapper** (`base+5 |= 0xC0`),
  select logical register 0 (`base+2←0`), round-trip **`0x55`** then **`0xAA`** through
  `base+3` under a control byte at `base+4`, verify both readbacks, then leave register 0
  unmapped (page `0x3FF`). The enable-first step matters — the mapper won't answer until
  `base+5` is enabled.
- **`bd_detect(tier)`** walks a **candidate table** (most-specific/likeliest first), skips
  any board failing `bd_slot_eligible(tier)`, returns the first whose probe succeeds.
  Ordering + distinct probe shapes prevent cross-matching (Kingston's 3-port probe never
  matches the single-register families probed before it). A `BUS16_ONLY` board (AST,
  Kingston) sits in the table but the slot gate skips it on a tier-0 8-bit slot.
- **`bd_count_pages(bd)`** sizes an *installed* board vs the descriptor ceiling: map each
  page through window 0, round-trip a **page-keyed signature** (`0x40|(p&0x3F)` — never
  `0xFF`/open-bus, never the anchor value) through the frame, and **re-check page 0 after
  each step** to catch a **wrap-aliasing** board (vs a floating one). Stops at the first
  gap. Feeds the auto EMS-level decision (a partially-stuffed board gets lean EMS 3.2).

## 7.4 Vendor-driver RE — the KTCEMM.SYS worked example (the repeatable process)

When there's no register doc, RE the vendor `.SYS`/`.EXE`. What worked for the Kingston
KTM-16AT / CHIPS 82C631:

1. **Acquire the driver legitimately, verify, keep it out of git.** Pulled `KTCEMM.EXE`
   (PKZIP self-extractor) from the Ardent Tool Kingston archive; extracted `KTCEMM.SYS`
   (SHA-256 recorded); stored under `artifacts/kingston-ktm16at/` which is **`.gitignore`d**
   (copyrighted vendor binary).
2. **Fingerprint the binary.** DOS character device name (`EMMXXXX0`), embedded strings
   (`82C631 EMS Mapper Installed`, `Chips and Technologies Neat System`, `Alternate
   register set(s) found`, version banners) — these confirm the controller family and
   split the driver into its **native C&T chipset path** (`OUT 22h,index`/`23h,data`
   indexed registers) vs the **add-in-board path** (the `IOADDR` base block — the one we
   model).
3. **Find the hot map primitive by disassembly.** Located the add-in map at offset
   **`0x1744`**: `out base+2, reg&0x3F` / `out base+3, page_lo` / `out base+4, page_hi&ctrl`.
   That *directly* gives the register model — and **rules out** the tempting wrong
   hypothesis (`EMIT_HIGH_OFFSET`, which several boards on the same `IOADDR` list use).
4. **Resolve each "gate" from the disassembly, not by guessing:**
   - *Window numbering* — the map takes a **direct** logical register (`AL&0x3F`); for the
     64 KB 4-window frame, windows are logical regs `0..3` (identity). (`@0x1744`)
   - *Unmap value* — physical page **`0x3FF`** kept verbatim in add-in mode. (`@0x1759`)
   - *Probe* — mirror the driver's own register test. (`@0x62f6`, enable `@0x1602`)
   - *Enable bit* — `base+5 |= 0xC0` before the mapper responds. (`@0x1602`)
   - *Page width* — high byte stores `(page>>8)&0x83` → `max_page=1023`. (`@0x1773`)
5. **Encode as a new emitter family + descriptor + probe, host-test, then wire into
   `bd_detect`.** `EMIT_KINGSTON_C631` + `bd_synthesize_map`/`synth_kingston_unmap`/
   `bd_probe_kingston`, tested in `test_ems_board.c`/`test_board_detect.c`, then added to
   the `bd_detect` table (`BUS16_ONLY` → recognized on 286+).
6. **Record open follow-ups distinctly from closed gates.** Closed: map/unmap/probe/width.
   Open (not gates): EMS-4.0 `>4`-window large-frame banking (the board exposes 64 logical
   registers) and the default `frame_seg`.

**General RE checklist for the next board:** legit-acquire + gitignore + hash → string/name
fingerprint → split chipset vs add-in paths → disassemble the hot map primitive → resolve
window-numbering / unmap-value / page-width / enable-bit / probe from code (cite offsets) →
new family only if none fits → descriptor + probe → host tests → `bd_detect` → catalog
entry with validation tier + closed-gates/open-follow-ups.

## 7.5 The 86Box `isamem.c` reference model (validate register models against emulation)

- 86Box `src/device/isamem.c` (pinned at **v6.0**, byte-identical to master @2026-06-27) is
  the **authoritative register source** for the four emulated cards, and the basis for our
  descriptors + `box_*.cfg` validation configs.
- It implements **two decode styles**, chosen at `isamem_init` (~`:842`; everything except
  Lo-tech gets high-offset):
  - **High-offset** (`ems_out`/`ems_in`): `io_sethandler(base + W*0x4000, 2, …)`, even port
    = page reg; `map = OUT (base|(W<<14)), P|0x80`; `unmap = OUT …, 0x00`; readback
    `page|(enabled?0x80:0)`; 7-bit page → max 127. → our **`EMIT_HIGH_OFFSET`**.
  - **Consecutive** (`consecutive_ems_out`/`_in`): `io_sethandler(base, 4, …)`, reg =
    `base+W`; written byte **is** the raw page; `unmap = OUT (base+W), 0xFF`. → our
    **`EMIT_CONSECUTIVE`**.
- **Per-card:** EMS-5150T (high-offset, base `{208,20A,20C,20E}`, **fixed D000 frame**),
  Lo-tech (consecutive, base `0x260`, E000 default), Above Board `iab` (high-offset, base
  `0x258`, configurable frame, 8/16-bit), AST `rampage` (high-offset, **fixed E000**,
  relative windows 0..3 — models the **XT** card).
- **Known validation gap:** 86Box's `rampage` models the **XT** RAMpage (relative windows
  0..3, fixed frame), but our `board_ast_rampage286` models the **286** card (absolute-UMA
  `window=seg>>10`, 9-bit page, per-map commit). Our emitter writes window 56 (for E000) to
  a card that only decodes 0..3 → no map. Not a code defect — **86Box models the XT, we RE'd
  the 286.** `EMIT_AST_RAMPAGE` stays golden-vector-verified; live cross-check needs real
  RAMpage-286 hardware.

## 7.6 Board classes & the remaining real-hardware gaps

- **Two board classes matter:**
  - **Bank-switched** — 16 KB pages reachable only through a UMA frame, no linear address.
    Serves EMS (tier-0, #78) and — via Phase 4 windowed Move — XMS (tier-1/2). This is what
    all four 86Box cards are.
  - **Linear / extended-configurable** — RAM linearly addressable above the motherboard top
    (e.g. KTM-16AT in **EXTENDED/NON-EMS** mode). Serves XMS as a **slow extent** (#79
    caching + calibration + migrate-on-Lock). **Needs no descriptor** — `cache_probe_extent`
    finds it by walking linear RAM. **No emulator emulates this class** → the #79 caching
    path has never run against an emulated board.
- **Open gaps / not yet modeled:**
  - `EMIT_INDEX_DATA` family — declared, not implemented.
  - AST RAMpage 286 — golden-vector only; 86Box models the XT variant (above).
  - Kingston KTM-16AT — host-model only; open follow-ups = EMS-4.0 large-frame banking +
    default `frame_seg`; a real board in **extended mode** is the best candidate for the
    first *real* #79 linear-board validation.
  - Every "TBD" board in catalog §3/§4 — the consecutive model is the safe first guess, but
    each needs a per-board register source before a descriptor is written.
  - **Real linear-board hardware** is the single biggest remaining validation gap across
    both #79 and Phase 4.

---

## 8. Key file map

| Area | Files |
|---|---|
| Board model / emitters | `rampage-jit/board.h`, `board.c`, `bd_io.c` |
| Board detection / probes | `rampage-jit/board_detect.c` |
| Board I/O simulation (host) | `rampage-jit/ck_io.c`, `ck_hal.h` |
| XMS EMB manager | `rampage-jit/xms_emb.c`, `xms.h` |
| Phase 4 windowed Move (uncommitted) | `rampage-jit/xms_board_move.c`, `xms_board.h` |
| EMS provider (tier-0) | `rampage-jit/ems_core.c`, `ems_move.c`, `ems_board.c`, `ems_provider.c` |
| Caching (#79) blob | `rampage-jit/cache_detect.c`, `cache_seam.c`, `cache_init.c`, `cache_head.asm` |
| Host test harness | `rampage-jit/host_test.sh`, `test_xms_emb.c`, `test_ems_board.c`, `test_board_detect.c` |
| Blob packaging | `rampage-jit/build_loadhigh.sh` |
| 86Box board harness | `rampage-jit/boardmap.c`, `box_*.cfg` |
| Docs | `rampage-jit/docs/{EMS_BOARD_CATALOG,86BOX_EMS_CARDS,BOARD_VALIDATION,ISA_BOARD_MEMORY,EMS_DESIGN}.md` |
| Plan | `~/.claude/plans/majestic-growing-comet.md` (Phase 4) |
| Vendor RE binaries (gitignored) | `artifacts/kingston-ktm16at/` |
