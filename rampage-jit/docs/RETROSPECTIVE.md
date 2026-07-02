# XMMx86 Project Retrospective

_Last updated: 2026-07-02 09:38 CEST · covers 2026-06-19 → 2026-07-02 · branch `feat/ems-tier0`_

## 1. Scope of this retrospective

Fourteen days from first commit to the Phase 4 end-to-end pass. The project set out to
build a hardware-bypass DOS memory manager and grew — deliberately, mid-flight — into a
single 20.7 KB binary spanning 8088/286/386+ (the 2026-06-22 XMM286 → XMMx86 rename marks
the scope decision), plus a full ISA RAM-board workstream: reverse-engineered register
models, a JIT board driver, EMS provision on an 8088, and finally XMS served out of a
bank-switched EMS board on a 286.

## 2. By the numbers

| Metric | Value |
|---|---|
| Duration / commits | 14 days, 97 commits (peak: 24 on 06-20) |
| Code (tokei, rampage-jit) | 11,248 LoC — 7,601 C · 2,140 asm · 814 headers · 345 shell |
| Comment density | 7,060 comment lines ≈ 0.63 : 1 — deliberately literate |
| Host verification | 723 checks, 27 suites, 25 test files, all green |
| Design/validation docs | 13 in `docs/` + 4,000 lines of Markdown |
| Shipping binary | `XMMX86.SYS` 20,706 B (three CPU tiers in one image) |
| CACHE build | 31,906 B (board-conditional; blob 4,446 B reclaimed when no board) |
| Boards RE'd | REMM.SYS (RAMpage), Intel Above Board, QEMM386 (reference), KTCEMM.SYS (Kingston/82C631) |
| Emulator validation | 86Box v6.0 headless: 8088 (glabios) EMS 4.0 · 286 (ami286) XMS-from-board e2e |

**Reading the pace honestly:** 97 commits / 11.2K LoC in 14 days is extreme by team
standards but this is a solo + AI-assisted exploratory project — all-new code (no ports),
no upfront 14-day plan, burst cadence (24 commits on the peak day) driven by session
rhythm rather than deadline. Review happened through the mechanical gates (723-check host
suite + byte-identical default build on every increment, user-approved commits) rather
than human code review. What made the pace *sustainable* rather than a scramble was the
early investment in those gates plus the literate style — every session could resume from
docs and comments instead of re-deriving intent. The tech debt in §6 was accepted
consciously (scope control), not forced by a timeline.

## 3. What shipped, in order

1. **Core JIT-tiered XMS engine** — resident image composed at INIT from detected-CPU
   modules only (#77); tier 0 = 2.9 KB, tiers 1/2 ≈ 10.5 KB engine bytes.
2. **Load-high + UMB provisioning** (#67, #71–74) — UMA classifier informed by the QEMM386
   RE; 55AA ROM pre-check; `/CLAIM /EXCLUDE /VERIFY`; the FreeDOS `DOS=HIGH` hang was
   *exonerated* by HIMEM-discrimination rather than worked around blind.
3. **EMS provider, tier-0** (#78) — LIM EMS over the board JIT, validated on an emulated
   8088 against a real register model (128-page Get/Alloc/Map/bank-switch read-back).
4. **Kingston KTM-16AT RE** (#85, #91) — four register-model gates closed from the
   KTCEMM.SYS disassembly in ~a day; produced the third emitter family
   (`EMIT_KINGSTON_C631`) and a reusable emitter-family taxonomy.
5. **RAM-board caching, Phases 1–2** (#79, #82–84) — slow-extent registration, SEED-time
   PIT calibration with honest `SPEED_UNKNOWN`, migrate-on-Lock with a partitioned free list.
6. **Native arm64 Watcom toolchain** — build + byte-identical gate on this Mac, no
   emulation; turned "target build-verify" into an every-increment step.
7. **Phase 4: XMS-from-bank-switched-EMS-board** (§8, #92–99) — five increments, each
   host-tested and build-verified; e2e proven on an emulated 286 where the board is the
   *sole* XMS source (1,952 KB pool, windowed Move round-trip crossing a page, fail-loud Lock).

## 4. What went well

### 4.1 The three-layer verification pyramid — with evidence, not faith
Each layer caught a bug class the layer below **structurally could not**:

| Layer | Caught | Why the lower layer couldn't |
|---|---|---|
| Host tests (723 checks) | logic/allocator/walk bugs continuously | — |
| Target compile (Watcom) | `far *bp, *op` declarator binding → NEAR `op`, segment truncation (W112) | host compilers have no far pointers |
| Emulator run (86Box) | un-bracketed A20 around the seed probe; a swallowed mover refusal (seed ran before the mover was proven) whose scratch-buffer echo fabricated a phantom 64 KB extent | host sim has no A20 wrap and its mover never refuses |

The **byte-identical default gate** (20,706 B, tier2 `0x2cda`) deserves special mention: it
converted "this optional feature can't affect the shipping binary" from a code-review hope
into a build-time proof, at every single increment.

### 4.2 Increment discipline
Phase 4 as five increments, each with its own tests + both-build verification, meant the
e2e failure (when it came) had a small search space: the fault had to live in the seed/
registration seam, not anywhere in five increments of code. The tree stayed always-green;
every commit was independently shippable.

### 4.3 Board-conditional blob architecture
Base-0 relocatable blobs (EMS, CACHE) placed by the INIT stub only when a board answers,
reclaimed whole otherwise. Non-board users pay **zero resident bytes** for board features.
Folding Phase 4 into the CACHE blob (measured at a few hundred bytes) instead of minting a
new blob was the right economy — the blob already linked the board layer.

### 4.4 Reverse engineering as a first-class workstream
Four vendor drivers RE'd. What made it effective was not the RE itself but two process
choices: each effort was driven by a **short list of named gates** (for Kingston: four
specific register-model unknowns) rather than open-ended disassembly — done means gates
closed, not "understood the driver"; and every result was distilled into the
**emitter-family taxonomy** (high-offset · consecutive · Kingston/C&T) rather than a
one-off driver, so each board makes the *next* board cheaper. The QEMM386 RE validated
the UMA classifier design before it was built.

### 4.5 Memory notes with executable recipes
The ami286 CMOS-repair recipe, written a week earlier, unstuck a bricked emulator boot in
minutes this session. The isolation/disposal discipline (profile-scoped SIGKILL, never the
bare binary) prevented both VM leakage and cross-project casualties. Notes that contain
*recipes* — exact byte offsets, exact commands — repaid their cost many times over; notes
that contained *status* went stale (see 5.4).

### 4.6 Fail-loud design choices
`base_kb = 0` poison on board handles, `resolve()` guards, Lock declining with `0xAD`
rather than pretending: every Phase 4 failure mode surfaced as an error code, never as
silent corruption. The e2e debugging in §5.2 was only *possible* because the system failed
loudly.

## 5. What went badly / what it cost

### 5.1 Emulator-harness fragility (the biggest recurring tax)
Headless 86Box ignores SIGTERM (8 zombie VMs accumulated one day before the
`timeout -s KILL` + scoped `pkill -9` discipline existed); a half-written CMOS NVR bricks
the AMI BIOS at a menu that ignores injected keys; the emulator binary is shared with
another project; config fields (`fdd_01_fn`) get silently rewritten. Each failure was
diagnosed and turned into a recipe, but the harness consumed real engineering days.
**Root cause: the harness was never scoped as a work item** — it was treated as incidental
setup, so every failure was handled reactively, mid-debugging, when it was most expensive.
By project end it *had become* a de-facto deliverable (versioned cfgs, `boardmap`,
`xmstst.c`, the CMOS recipe) — it should have been chartered as one on day 1.

### 5.2 The phantom-extent hunt: theory outran instrumentation
The 64 KB phantom cost ~4 boot cycles (~90 s each plus rebuilds) because the first theory
("the emulated board decodes only 2 page bits") was plausible, wrong, and untested — two
"fixes" were shipped against it before any measurement contradicted it. What cracked it
was adding a **discriminating probe** to the client — Lock's linear address answered
"which pool is this handle really in?" in one run, then tracked the phantom as the clamp
moved it (1024 → 1088 KB). (Even that run's conclusion — "mover self-alias" — was still a
theory; the 2026-07-02 code read found the truth: the seed ran before the mover was ever
*proven* — `g_fast` is established lazily on the first Move, the seed fires on the first
XMS call — so every copy refused with rc≠0, and the seam swallowed the rc, echoing its
scratch buffer. The mover never executed at all.)
**The deeper failure is §5.5's:** the driver's own telemetry (postcards) was dead in this
environment, and debugging started anyway. With working driver-side trace, the phantom's
origin would have been visible on run 1; the bespoke probe was compensation for absent
observability, not cleverness to celebrate.

### 5.3 Watcom/toolchain landmines, paid for one at a time
`INCLUDE` unset → E1055; `far *bp, *op` binding `far` to the first declarator only;
cross-blob direct symbol calls → E2028; wire-format structs needing explicit packing. All
now documented (COMPACTION_HANDOFF §6) — but each was discovered by losing a cycle to it
first, and the documentation was **batched at compaction time** instead of written at
discovery. Concrete practice going forward: the commit that fixes a toolchain landmine
also appends it to COMPACTION_HANDOFF §6 — same commit, or it didn't happen.

### 5.4 A wrong "blocked" call from a stale absence claim
The Phase 4 memory note declared 86Box "not installed on this Mac" after searching
/Applications, Homebrew, and ~/Development — it was in `/private/tmp` the whole time, and
its own log (`86box.log` → "Emulator path:") said so. The user's insistence ("just search
for it") was cheaper than the false blocker. **Absence claims need positive evidence —
check process logs, lsof, and the filesystem the artifact was last seen on before
declaring an environment blocked.**

### 5.5 Blind driver during e2e
*(Corrected 2026-07-02, twice.)* First correction: the patched 86Box **does** have a
`[POST80]` stderr capture — the probes proved it on the glabios/XT profile on 2026-06-28;
during the phantom hunt the driver's trace knobs (`LHTRACE` / `CACHE_TRACE`) were simply
never turned on. Second correction: the capture is **profile-dependent** — on the ami286
profile no `[POST80]` output appears even with `postcard_enabled=1` (likely the AT
machine claims port 80h), so 286-profile debugging needs a different channel. The one
that works everywhere a board exists: **stash diagnostics in board RAM** (a high page the
pool won't allocate) and read them back post-mortem with `boardmap dump` — this is how
the 122-page puzzle was closed in three boots. **Practice stands, sharpened: verify the
telemetry channel with a smoke emission at harness bring-up, per profile; where no port
capture exists, the board itself is a persistent mailbox.**

## 6. Open items and technical debt (honest list)

| Item | Weight | Notes |
|---|---|---|
| ~~286 LOADALL "self-alias"~~ | **RESOLVED 2026-07-02** | Misdiagnosis: the mover never ran. Root cause was an ordering + fail-loud gap — the seed probe borrowed the mover before `fast_path_ensure` had proven it (`g_fast=0` → every copy refused rc≠0), and the seam swallowed the rc, echoing its scratch buffer as a phantom block. Fixed: seed proves the mover first; peek reads open bus on refusal; refusals plumb through the windowed Move (Move → 0x8E, Lock-migrate → clean rollback + 0xAD); the single-block mask removed. Full-fat e2e (286 + 1 MB ext + board) passes: mover live, spill, board round-trip, **Lock-migrate with byte-for-byte data survival**. LOADALL mover now proven on 86Box. |
| No linear-board target exists in any emulator | structural | All 4 emulated ISA boards are bank-switched; #79's core value prop has *never run* against its actual target. Real hardware or a custom 86Box device model are the only exits. |
| #73 load-high positive HIGH-relocation demo | pending | Auto-detect promotion gated on it. |
| #78 EMS provider formally open | close or re-scope | Functionally validated on 8088; the task should be closed with a residual-gap note (EMS 4.0 alternate register sets?). |
| board↔board Move, board-EMB realloc | deferred by design | Fail loud (`0x8E` / `0xA0`) today. |
| UMA frame auto-reservation (`xms_umb_setup_from_uma`) | deferred | `/EXCLUDE=` covers it manually; the e2e didn't even need that (no `DOS=UMB`). |
| AST RAMpage 286 validation | blocked | 86Box emulates only the XT variant. |
| Real-hardware validation | unstarted | Everything so far is emulated. Vintage 286 + a readable ISA board is the next credibility step. |

## 7. Transferable lessons

1. **Verification layers must each catch a distinct failure class — and you should be able
   to name a real bug per layer.** If a layer has never caught anything the others
   couldn't, it's redundant; here, all three earned their place within one feature.
2. **Make invariants build-time proofs.** The byte-identical gate is the pattern: any
   optional feature should ship with a mechanical check that the non-optional artifact is
   untouched.
3. **Observability before theories.** The proactive form: verify a telemetry channel at
   harness bring-up, before debugging needs it. The reactive fallback when observability
   is absent: make each expensive run a probe that *splits the hypothesis space* — never
   ship a fix for the favorite hypothesis on run N when a discriminating measurement is
   available for the same price.
4. **Harnesses for exotic targets are deliverables** — concretely: version-controlled
   configs, a documented bring-up recipe (CMOS bytes, kill scoping, floppy authoring), a
   telemetry smoke test, and a named doc that recipes land in the day they're discovered
   (here: the 86Box docs + COMPACTION_HANDOFF).
5. **Write the absence of things down with evidence**, or don't write it down: the one
   materially wrong memory note was an unverified "X doesn't exist."
6. **RE pays compound interest** when each board is distilled into a family/taxonomy
   rather than a one-off driver.
7. **Literate code (0.63 comment ratio) + 13 design docs is what made 14-day velocity
   survivable across context resets** — every session could re-derive *why*, not just *what*.

## 8. Recommended next moves (priority order)

1. ~~Fix the 286 word-mover linear truncation~~ **Done 2026-07-02** — see §6: misdiagnosed;
   real fix was seed-time mover proving + fail-loud rc plumbing. The 122-vs-128 residual
   is also **closed (2026-07-02): not a bug** — `bd_count_pages` returns 128 in every
   context (proven by a board-RAM diagnostic stash: blob wrote 128, engine read 128,
   `g_bfree[0]={0,128}`); the 96 KB delta is **FreeCOM's XMS swap allocation**, which on a
   0-ext machine correctly spills to the board (QueryFree reports *free*, not capacity).
   Bonus: FreeCOM has been running its shell swap through the Phase-4 windowed Move on
   every 0-ext boot — incidental real-workload validation.
2. ~~Close #78 formally; run the #73 positive relocation demo~~ **Done 2026-07-02** —
   #78 closed; the #73 demo ran ON THE EMULATOR after all, by minting the "rig" out of
   the board itself: pin the board's top two pages into frame windows 2+3 at INIT as a
   32 KB writable-UMA claim (the QRAM trick), then the existing HIGH path relocates the
   engine into it. `xmshigh: HIGH — engine at D800:0000`; full suite green on both
   profiles with the engine executing from board RAM. Auto-detect promotion is now a
   *decision* (the boot-time probe+pin semantics on real adapters), not a blocker.
3. Add COM1 postcards to the driver trace for emulator-blind ports.
4. Plan a real-hardware validation pass (the single biggest credibility gap).
5. Consider upstreaming a linear ISA RAM-board device model to 86Box — it would close the
   structural #79 gap for everyone.
