---
name: xmm286-loadhigh-design
description: XMM286
metadata: 
  node_type: memory
  type: project
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

XMM286 #67 "load high" final architecture (user decision, 2026-06-21), for the
xmm286/rampage-jit driver. Supersedes the earlier HMA-slack-primary plan.

**Design law (the key correction):** a `DEVICE=` driver can only reduce its
conventional footprint by reporting a smaller resident-end **at INIT return**.
After INIT returns the footprint is FROZEN, and it is part of the DOS/device
resident area — NOT an MCB you can shrink (`4Ah`) or free (`49h`) later. So
*anything that must shrink conventional must happen before INIT returns.*

**`INT 21h AH=48h/49h/4Ah` are a dead end during DEVICE INIT** — confirmed on
86Box FreeDOS: `48h` HANGS in device init (DOS's allocator state isn't the normal
post-boot one). Rule: a memory manager sizes itself via the INIT resident-end
arithmetic, never via `48h`. (Marker bisection: marker before `48h` shows, after
does not.)

**Consequence — HMA-4A02 cannot recover conventional memory.** `4A01`/`4A02`
(DOS HMA sub-allocator) only exist after `DOS=HIGH`, which is after `DEVICE=`. So
a post-boot HMA relocation can move *execution* into the HMA but cannot release
the original low resident engine. Classification:
- HMA-via-4A02 (#67.2): optional LATE relocation; elegance/perf/experiments;
  NOT a conventional-memory saving. Demoted.
- UMB-at-INIT (#67.1): the real conventional-saving path. PRIMARY.

**UMB-at-INIT (the primary architecture):** at DEVICE init — (1) load normally,
(2) probe UMA C000h-EFFFh, (3) actively verify candidate RAM (write/read/restore,
ROM-exclude), (4) pick a safe contiguous UMA window >= engine size, (5) copy the
hot engine DIRECTLY into UMA (the manager owns the RAM — no `48h`, and UMA is not
the frozen device block), (6) point INT 2Fh dispatch / far entry into UMA,
(7) leave only a tiny low stub (device header + INT 2Fh trampoline + entry ptr),
(8) return resident-end right after the stub. Result: DOS keeps only the stub;
the engine lives in UMA. UMB is a paragraph segment at offset 0 -> NO reloc table
needed; it's below 1 MB / A20-independent -> no HMA-init-at-boot hang. Coexists
with `DOS=HIGH` (DOS takes the HMA; we take a UMB).

**UMA claim risk + protocol** (the real remaining risk — conservative classifier
reports 0 UMBs but RAM exists at C000-EFFF): multi-stage — exclude A000-BFFF
(video), F000-FFFF (sys ROM), and treat C000-C7FF as suspicious (VGA option ROM);
scan for 55 AA ROM signatures; active write/read/restore RAM test at multiple
offsets; stability re-test; claim only contiguous verified RAM. Honor overrides
`/CLAIM=C000-EFFF`, `/EXCLUDE=`, `/VERIFY`. Default safe range likely D000-EFFF.
Do NOT silently claim C000-C7FF.

**Post-boot companion (NOT primary):** a minimal-CONFIG stub + AUTOEXEC enhancer
that 4A02-installs the engine into the HMA *could* keep low footprint tiny, but
XMS would be unavailable during CONFIG.SYS and it's a fragile two-part product.
Possible later "personality," not the core.

De-risked + committed (transfers to UMB-at-INIT): the relocatable engine
(`xmmeng.asm`, base-0 build, lazy one-time init — boot-safe LOW, hangs only in
the HMA), A20 as a method ID not a pointer (`xms_a20.c`, relocation-safe state),
`running_high()` (`ckhigh.asm`), reloc table via diff-of-two-builds (358 entries,
complete — needed only for an in-place no-UMA fallback, not the UMB path which is
offset 0). Commits: 5c986ca, 6f8ac31, 06dbe5c.

**IMPLEMENTED + committed 2026-06-21 (UMB-at-INIT):** `xmm286.asm` (stub) +
`xmmeng.asm` (engine) + `build_loadhigh.sh` (engine at 3 bases → reloc.bin diff →
stub; the `.bin` are gitignored, regenerate with the script). Build order
`CODE/ITEXT/DATA/BSS` keeps the lazy `xms_driver_init` resident; `ENG_END`/DGROUP
`0x31f4`. Load-high is **gated behind `-dLOADHIGH`**; the DEFAULT build relocates
the engine in place and runs LOW (no destructive UMA probe at boot → boots
everywhere). Both variants build clean.

**2026-06-23 UPDATE — wall #1 was WRONG + a real safety bug found/fixed (see
docs/XMS_VALIDATION.md #67).** (a) The old "ami286 has no usable UMA / open bus"
claim is incorrect. Both dev machines have writable UMA, but NOT free+writable at
INIT in the safe window: 86Box ami286/p65up5 D000-EFFF is RO-shadow AT INIT (a
per-16K write/read probe in the stub at DEVICE-init reads every block NON-writable,
even though umascan AT AUTOEXEC reports it writable; a conventional-RAM sanity probe
2000h:0=writable proves the probe is correct; umascan-style guard access makes no
difference). QEMU i440FX: D000-DFFF open bus, E800-EFFF writable but = the live
SeaBIOS. (b) **uma_find had a serious safety bug**: it claimed ANY writable 825-para
run; on QEMU that was the BIOS at E800, and copying the engine over it HUNG the box
*after* INIT returned (staged stub trace via ports 80h+E9h reaches marker 6B=return,
then FreeDOS wedges). do_init's HIGH-path logic itself is CORRECT (copy→repoint→
hook→return all complete). **FIX (committed-pending): default scan ceiling lowered
to UMA_HI=0E000h (D000-DFFF only), excluding the E000-FFFF system-BIOS region.**
Re-validated: default -dLOADHIGH now boots CLEAN on QEMU (uma_find→0, LOW fallback,
XMS works). UMA_LO/UMA_HI are now nasm-overridable (`-dUMA_LO=`/`-dUMA_HI=`), and
the stub trace is `-dLHTRACE` (build_loadhigh.sh: `LHTRACE=1`, `NASMEXTRA=`). Net:
mechanism logic-validated + made SAFE (never clobbers BIOS, LOW-fallback when no
free UMA); a POSITIVE relocation demo still needs a rig with free writable UMA at
INIT (real NEAT hardware w/ the 384K hole as DRAM, or a chipset the driver programs).

ORIGINAL (superseded) wall list: (1) dev `ami286` has no usable UMA (shadow
off → C000-EFFF open bus); needs a UMA-capable rig. (2) post-`DOS=HIGH` hang —
**CORRECTED 2026-06-22 (XMSTools run + HIMEM discriminator): XMM286 EXONERATED.**
The FreeDOS-on-286 failures are XMS-driver-INDEPENDENT. Discriminator: swap the
XMM286 driver for MS-DOS 6.22 HIMEM.SYS (286-capable) on the SAME FreeDOS image —
(a) DOS=HIGH hangs at the IDENTICAL "allocated 43 Diskbuffers in HMA" point, and
(b) without DOS=HIGH, FreeCOM crashes with the SAME `Invalid Opcode`. Both fail on
HIMEM too → it is NOT XMM286. Root cause: **FreeDOS 1.3's FreeCOM (0.85a, XMS_Swap,
WATCOMC) is a 386 build that faults on the 286** (the kernel runs far enough to
print the buffer message; the SHELL is what dies). MS-DOS's 286-clean COMMAND.COM
+ XMM286 + DOS=HIGH booted fine earlier — that is the real signal. So XMM286's
DOS=HIGH path is fine; to test FreeDOS on a 286 you need an 8086/286 FreeCOM, not
the 386 build. The A20 analysis below is **SUPERSEDED** — kept only for the lesson
that the `xms_hma_in_use` a20 guard was wrong (it regressed MS-DOS). docs/
XMS_VALIDATION.md #67 still carries the old A20 root-cause and needs the same
correction.
ORIGINAL (superseded) investigation: MS-DOS 6.22 + XMM286 + DOS=HIGH boots CLEAN.
REFINED 2026-06-22 (XMSTools shell hunt): the FreeCOM fault is the **XMS_Swap path
itself, NOT the C codegen** — BOTH prebuilt 8086 builds from FDOS/freecom releases
crash identically on the 286: 0.85a BORLANDC (Borland/Turbo C can't even emit 386
insns) AND 0.86 WATCOMC, both `Invalid Opcode` after a couple of program execs
(the swap-out). So a plain 8086 FreeCOM is NOT enough — you need a **no-xms-swap**
build, which is NOT shipped prebuilt (build from source; build.sh is DOS/Linux-
oriented, awkward on macOS). MS-DOS 6.22 COMMAND.COM as the FreeDOS shell FAILS
too ("Incorrect DOS version" — it version-checks the kernel). So XMSTools on a 286
needs either a FreeCOM no-xms-swap build or a different 286-clean shell. JWasm
v2.21 built locally (macOS, malloc.h shim + manual link) at /tmp/JWasm; the 10
XMSTools .exe assembled at /tmp/XMSTools.
CAPSTONE (experiment (a), 2026-06-22): with `SWITCHES=/N` (disables the F5/F8
key-wait that the auto-Enter harness was tripping), **MS-DOS 6.22 + XMM286 +
DOS=HIGH boots to A:\> AND execs a child program fine** — sentinels prove the
child ran ("CHILD RAN") and control RETURNED ("DONE"). The reboot-cycling seen
after the prompt is a harness/env artifact, NOT XMM286 (MS-DOS + HIMEM.SYS +
DOS=HIGH + the same child exec reboot-cycles IDENTICALLY). So XMM286's DOS=HIGH +
program-exec path is correct on MS-DOS, matching HIMEM exactly. This CLOSES the
FreeDOS question: exec-while-DOS-in-HMA works on a 286-clean shell (MS-DOS);
FreeDOS's failures are purely its 386-build FreeCOM. XMM286 fully exonerated +
DOS=HIGH validated on its primary target.
The FreeDOS kernel's own XMS use is ONLY Request HMA (01h once, inithma.c) + A20
Local Enable/Disable (05/06, kernel.asm `_ENABLEA20`/`_DISABLEA20`); it relocates
its kernel to FFFF: with int vectors pointing straight into `FFFF:xxxx` and execs
EVERY program via `load_transfer`→`exec_user(irp,1)`→`_DISABLEA20` (06,
task.c:394). HYPOTHESIS A — "the exec-time 06 drops A20 while the kernel is in the
HMA → shell's INT 21h wraps": **TESTED + REJECTED**. Applied a fix (xms_a20.c
`a20_apply`: suppress physical disable when `xms_hma_in_use()`, not just
`running_high()` — `if (!on && (running_high() || xms_hma_in_use())) return
HAL_OK;`) and FreeDOS STILL hangs at the SAME spot. **REVERTED 2026-06-22 — that
fix is WRONG**: making Local Disable a no-op while a client owns the HMA breaks
MS-DOS's go-high A20 self-test (it does 05/06/05 = enable, DISABLE, enable; with
Disable suppressed it sees A20 stuck-on and the test fails). Real XMS managers
honour Local Disable; a20_apply keeps only the `running_high()` guard (OUR engine
in HMA). So this hang is NOT A20-related at all. ACTUAL localization (postcard trace, runs from stdout):
go-high is fine (`…01 EE 06 EE`), then **FreeCOM** (the shell, NOT the kernel)
does `09`(Alloc EMB) `EE` + `0B`(Move) `EE` and the box WEDGES right after the
`0B` Move — FreeCOM prints nothing, CPU wanders (F000 BIOS timer ISR + low segs).
DESCRIPTOR + MOVER AUDIT (2026-06-22, FreeCOM source FDOS/freecom + xms_emb.c):
the `09`/`0B` is **FreeCOM's kswap startup swap-out** (shell/cswap.asm `XMSexec`):
alloc XMS, Move its TRANSIENT out (`mov ah,0bh; si=XMSsave; call XMSdriver`,
cswap.asm:341), then run a low resident stub (`real_XMSexec`) that does int21h
resize+exec of the first autoexec child. Two source facts: (a) FreeCOM does NOT
check the Move result (`;;TODO: test of result` cswap.asm:345); the graceful
"proceed without swapping" fallback is only at CONTEXT SETUP (command.c:259), so
once it commits, a bad swap-out has no fallback. (b) BOOTOK sentinel ABSENT proves
FreeCOM hangs BEFORE its first autoexec line → it's the swap-out, not fdapm.
RULED OUT: (1) loadall_move register/seg clobbers (AX/ES/FLAGS) — MASKED by the
xms_entry wrapper (restores all caller regs from g_regs); only bite DIRECT callers
(xmscheck), not FreeCOM via the entry point. (2) A20 — added a spec-compliant
A20-around-move fix (xms_emb_move brackets the copy with Local Enable/Disable;
xms_emb_move previously did NO A20 mgmt — a real latent bug, fix KEPT) and FreeDOS
STILL hangs identically → A20 is already on during the move. So the move DATA is
physically correct. Our engine RETURNS from the 0B (`EE` traced); the hang is in
FreeCOM's resident-stub continuation (int21h resize/exec → HMA kernel) AFTER the
move. **STUB-TRACE RESULT 2026-06-22: our 0B Move returns SUCCESS (AX=1).**
Captured by instrumenting the RESIDENT stub trampoline (xmm286.asm xms_entry_tramp,
`-dSTUBTRACE` via `STUBDEF=`): wrap the far-jmp as a far-CALL, then `out 80h, AL`
the Move result. The stub is NOT relocated, so this is immune to the engine
fragility that broke every ENGINE-side trace. After the BIOS POST codes the
trampoline emitted `01` = AX=1 = success. So **the Move is NOT the bug** — it
succeeds, with correct data (A20 on during it via the around-move bracket). The
hang is purely DOWNSTREAM: FreeCOM's resident stub then does int21h resize (4Ah) +
exec (4Bh) into the HMA-resident kernel, i.e. the "int21h/exec-while-DOS-in-HMA"
path (FreeDOS vectors int21h straight into FFFF:, needs A20 on at entry; the
kernel's shell-exec 06 dropped it). The clean a20 guard for THIS is unknown — my
`xms_hma_in_use()` attempt regressed MS-DOS (A20-toggle test) so it's not viable;
the real fix must let A20 toggle for tests yet be on when the HMA kernel is
entered (HIMEM/MS-DOS do it with a LOW int21h entry stub that re-enables A20 — see
kernel.asm; FreeDOS lacks that stub, vectoring direct to FFFF:). NEXT: trace what
FreeCOM's resident stub does post-move (the resize/exec) + the A20 state at the
first int21h-into-HMA after the shell exec. MS-DOS comparison BLOCKED (won't boot
in current env). General DOS=HIGH bug ruled out (MS-DOS idle boots clean earlier). **TOOLING BLOCKER**: instrumenting the
relocatable ENGINE is unreliable — clean POST80 (9782B) reaches the engine, but
ANY added engine code (TRACE_A20 9798B, asm desc-dump 9814B) corrupts the
build/install (crash, blank screen, 0 engine calls). Looks size-/copydown-/reloc-
sensitive near ~9790B; root not found. To trace runtime state, instrument the
RESIDENT STUB (xmm286.asm, NOT relocated) instead, or fix the engine build
fragility first. Trace tool:
`-dPOST80` (xmmeng.asm, via `ENGDEF=`) emits XMS fn# / `C0`,`C1` init / `EE`
return to port 80h; the patched 86Box postcard logs `[POST80] XX` via
`fprintf(stderr)` (postcard.c:149) and ALSO dumps screen text + CPU/BDA state to
stderr — so capture **86Box STDOUT (`2>&1`), NOT the `-L` logfile** (the -L log
only gets the boilerplate header). `CEXTRA=` in build_loadhigh.sh passes C-side
flags. flush-on-hang, unlike COM1.
(3) no flush-on-hang trace: 86Box `char_file` serial buffers fwrite, flushes only
on clean close, so `com1.txt` is empty after a `kill` — see [[xmm286-86box-isolation]].
~~TODO when a UMA rig exists~~ — /CLAIM//EXCLUDE//VERIFY (#72) + 55AA (#71) shipped
2026-06-23; wall #2 closed (FreeCOM 386-build, above).

**#73 POSITIVE DEMO: PASSED 2026-07-02 — board-backed UMA (the QRAM trick).** The
"rig" is mintable from a bank-switched EMS board: new blob entry `CACHE_OFF_UMAPIN`
(offset 11, cache_head.asm/cache_init.c `cache_uma_pin`) runs at INIT **before
uma_find**, executed IN PLACE in the load image (cache_reloc_words is now
delta-based via `cache_cur_base`, so the image can be re-based for final placement).
It detects, counts (frame pokes, INIT-safe), **pins top-2 pages into frame windows
2+3** (32 KB claim at frame+0x800, scrubs sig residue vs the 55AA check), returns
(pool<<16)|claim_seg. uma_find finds it naturally; the stock HIGH path relocates the
engine into board RAM. Pool count travels stub → engine boot header offset 12
(`boot_pin_pool`) → `cfg->pin_pool`; **SEED must NOT re-walk when pinned** (window 0
alias would overwrite the live engine). WINDOW LAW: W2/W3 registers never written
post-pin; W0 = count walk + Phase-4 Move only; W1 free. Boards needing the JIT map
emitter (bd_map_io=0: AST/Kingston) don't pin.
**EMS-build twins (2026-07-02, user-directed): `/EMS32` + `/EMSHIGH` DEVICE= options.**
`/EMS32`: AH=0x32 level-cap through the detect thunk (both EMS thunks now pass caller
AX: AL=tier, AH=cap) → lean-3.2 residency + dispatcher refuses 4.0 (probe `E3 32`,
`EE 84`); measured 13,648 B. `/EMSHIGH`: EMS_OFF_UMAPIN (offset 6, ems_uma_pin in
CODEINIT) pins the board's TOP page into frame window 3 → uma_find claims the 16 KB
window → whole tier-0 driver relocates into it; measured **464 B conventional** on
glabios+ems5150 with probe green (`E6 7F` = pool excludes the pinned page; window
law: g_ems_win_avail=3 gates 44h/50h/restore/58h; g_ems_unpinned INVERTED-init 1 so
it lives in _DATA and the exclusion re-applies on the post-placement re-detect).
BREAKS strict EMS 3.2 4-page-frame clients — opt-in only. Options compose.

Results (86Box ami286+ems5150, `LHTRACE=1 CACHE=1 ./build_loadhigh.sh LOADHIGH`):
`xmshigh: HIGH — engine at D800:0000`; 0-ext QueryFree 1920 (126 pages − FreeCOM
96K) all-pass; full-fat 2947 KB with mover-live + spill + Lock-migrate all-pass
WHILE the engine executes from board RAM. Regressions: plain CACHE unchanged
(1952, LOW); LOADHIGH no-board → clean LOW fallback. Auto-detect promotion is now a
DECISION (boot probe+pin semantics on real adapters), no longer blocked — real-NEAT
validation still the gold standard. Also learned: 86Box `char_file` COM1 buffers
until clean close (empty after kill) — use RESULT.TXT / board-RAM stash channels.
