---
name: xmm286-86box-isolation
description: Run XMM286 86Box from its OWN profile (/tmp/xmm286vm); another project shares /tmp/86boxvm and the 86Box binary
metadata: 
  node_type: memory
  type: feedback
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

When validating xmm286 on 86Box, use an ISOLATED profile dir, NOT the shared
`/tmp/86boxvm`.

**Why:** another project (a `p65up5_cp55t2d` Pentium board) shares `/tmp/86boxvm`
*and* the `/tmp/86box-src/build/src/86Box` binary. On 2026-06-21 it overwrote
`/tmp/86boxvm/86box.cfg` to `machine=p65up5_cp55t2d`, `cpu=pentium_p54c`,
`gfxcard=none` and ran its own instance (PID 25275) on my profile dir. Symptoms
of contamination: blank headless screen dumps (gfxcard=none = no video), boot on
the wrong CPU, and floppy/profile contention. The shared binary also means
`pkill -9 -f 'build/src/86Box'` kills the OTHER project's VM (and theirs races
mine).

**How to apply:**
- Run XMM286 from `/tmp/xmm286vm` with its own pinned cfg (`machine=ami286`,
  `mem_size=2048`, `gfxcard=cga`, `serial1_device=file` -> com1.txt) and its own
  `fd.img`. (cfg created 2026-06-21; recreate if missing — see git history / the
  XMS_VALIDATION doc.)
- Capture the launched PID and kill ONLY that PID at the end. Do NOT
  `pkill -9 -f 'build/src/86Box'` — it kills the other project's instance.
- **ALWAYS dispose of the instance after use — headless 86Box IGNORES SIGTERM.**
  So `timeout N env ... 86Box ...` does NOT end it (timeout's default SIGTERM is
  swallowed → BOTH timeout and 86Box hang), and a plain `pkill -f ...` (also
  SIGTERM) leaves it running. Each run then leaks a live instance; they pile up
  (hit 8 zombies on 2026-06-28). Use **`timeout -s KILL N`** (or `-k 2 N`) to launch,
  and reap with **`pkill -9 -f '86Box -P /tmp/<profile>'`** (SIGKILL, scoped to the
  profile dir so it never touches the other project's `/tmp/86boxvm`). Verify
  `pgrep -fl 86Box` shows none before moving on.
- Clear `/tmp/xmm286vm/nvr/*` per run (CMOS-mismatch trap), not the shared dir.

Headless harness still works from any profile (the Enter-injection + screen-dump
patch keys off `QApplication::platformName()=="offscreen"`, built into the binary).
See [[xmm286-loadhigh-design]].

**ami286 boot freeze fix (CMOS) — DON'T `rm -f nvr/*`.** A blank/half-written
`ami286.nvr` (e.g. after a `kill -9`'d run) makes the AMI NEAT BIOS flag a
keyboard error + halt at the `EXIT FOR BOOT` menu, which ignores the harness's
injected Enter → permanently stuck. Fix headlessly by patching the standard CMOS:
`0x0E=0x00` (diag OK), `0x0F=0x00`, `0x10=0x40` (floppy A=1.44MB), `0x14=0x21`
(equip), `0x15/16=80 02` (640K base), `0x17/18=00 04` (1024K ext), zero `0x19-0x2D`,
`0x30/31=00 04`, `0x32=0x20`, then checksum = sum(`0x10..0x2D`)&0xFFFF stored
big-endian at `0x2E/0x2F`. One clean boot (FreeDOS+`fdapm poweroff`) then lets
86Box rewrite a fully-valid nvr. KEEP the nvr between runs (only clear com1/RESULT).

**Win9x (MS-DOS 7.0/7.1) needs a 386+** — it refuses to boot the 286 ("requires a
386 or better"). Only `ami286` + `p65up5` (Pentium) machine ROMs exist in this set
(no 386 ROM). To run Win9x DOS, use a SEPARATE isolated profile (`/tmp/xmm286p5`)
with `machine=p65up5_cp55t2d cpu_family=pentium_p54c mem_size=32768 gfxcard=none`
and COPY the other project's known-good `p65up5_cp55t2d.nvr` (it boots floppy) — do
NOT modify `/tmp/86boxvm`.

**86Box drops `fdd_01_fn` / resets `fdd_host_buffering` from the cfg.** On some
exits 86Box rewrites 86box.cfg and removes the `fdd_01_fn = ...` line entirely
(symptom: "DRIVE NOT READY ERROR / Insert BOOT diskette in A:" — the image is fine,
mtools reads it, but no floppy is mounted) and resets `fdd_host_buffering` to 1.
A `sed s/fdd_01_fn = .*/.../` is then a NO-OP (no line to match). Fix robustly with
python: insert `fdd_01_fn` after `fdd_01_type = 35_2hd` if absent, and force
`fdd_host_buffering = 0`, BEFORE each run.

**xmscheck `xms_hma_request` corruption — NOT the #67 hang** (2026-06-22):
standalone xmscheck.exe CORRUPTS memory (emit writes repeating garbage in a loop =
smashed stack/return) when it calls `xms_hma_request` AFTER the LOADALL fast-mover
self-test. Bisected: an `xms_hma_request` placed BEFORE the self-test PASSES, and
stubbing the post-self-test call lets xmscheck reach 10/10 incl. `EMB move`. So the
LOADALL self-test (loadall_move) leaves state that a subsequent `xms_hma_request`
detonates. CRUCIAL: the RESIDENT driver calls Request HMA (DOS=HIGH) BEFORE the
self-test (deferred to first Move), so it does NOT hit this ordering — it's an
xmscheck test-ordering artifact, NOT the #67 post-DOS=HIGH hang (that one is DOS
copying into the HMA after a pre-selftest request). Still a real defensive bug;
root mechanism needs disassembly of loadall_move's register/segment restore.
Also: the Makefile xmscheck.exe target WAS missing ckhigh.obj (running_high_
undefined) — FIXED 2026-06-22 (added ckhigh.obj dep + rule). Same class as the
host_test.sh EMB-test line that was missing xms_a20/mm_provider/ck_io (also fixed):
the #67 A20-around-Move + running_high changes added deps the build targets lagged.

**COM1 serial trace is USELESS for a hang.** `serial1_device=file` (char_file.c)
`fwrite`s TX but only `fflush`/`fclose`s on a CLEAN machine close
(`char_file_close`). A hung guest gets `kill -9`'d → the stdio buffer is never
flushed → `com1.txt` is 0 bytes regardless of how much was transmitted (confirmed
2026-06-21 tracing the post-DOS=HIGH hang: empty file). To trace a hang you need a
flush-on-write channel — patch `char_file_write` to `fflush` after the `fwrite`,
or write trace bytes to the floppy via per-call `INT 13h` (the floppy DOES survive
a kill: `fdd_host_buffering=0` + per-line open/write/close, as `xmscheck` does).

**Postcard trace goes to STDERR, not `-L`.** With `postcard_enabled=1` the patched
binary logs `[POST80] XX` via `fprintf(stderr)` (postcard.c:149) and also dumps
screen text + `[CPU t=]`/`[BDA t=]` state to stderr. So launch with
`... 86Box -P /tmp/xmm286vm > out.txt 2>&1` and read `out.txt`; the `-L` logfile
only ever contains the ROM/asset-path header. Screenshots auto-dump (offscreen
patch) to `/tmp/xmm286vm/screenshots/Monitor_1_*.png` — readable as images; the
final one shows the hang screen.

**The 86Box ROM set lives in `/tmp` and gets cleaned.** `roms/machines/ami286/`
(AMIC206.BIN, 64K) + `roms/video/` vanished from every search path on 2026-06-22
(symptom: 86Box launches, Qt offscreen comes up, but the guest NEVER executes — 0
screenshots, 0 postcard codes, header-only log, `timeout`→124; NOT a code hang).
Restore cheaply: `git clone --depth 1 --filter=blob:none --sparse
https://github.com/86Box/roms /tmp/xmm286vm/roms` then `git -C /tmp/xmm286vm/roms
sparse-checkout set machines/ami286 video`. `/tmp/xmm286vm/roms/` is 86Box's first
ROM search path. Check `roms/machines/ami286/AMIC206.BIN` exists BEFORE blaming a
run. (Binary is `/private/tmp/86box-src/build/src/86Box`; emulator path is in the
`-L` log header.) **The `glabios` 8088 profile needs `machines/glabios/` too** —
86Box v6.0 wants `GLABIOS_0.4.0_8{X,P,S,TV}.ROM` (+V20 `V*` variants); fetch them
straight from `raw.githubusercontent.com/86Box/roms/master/machines/glabios/` (the
files there ARE the open-source GLaBIOS GPLv3 builds, ~8K each; the cfg's
`bios = glabios_040_8088` picks one). `gfxcard=cga` needs **no** separate video ROM
(86Box embeds the font). Re-validated 2026-06-28 after another `/tmp` wipe.

**MS-DOS boot needs `SWITCHES=/N` under the headless harness (SOLVED 2026-06-22).**
MS-DOS 6.22 hung at "Starting MS-DOS..." under the offscreen harness — NOT a
ROM/env/image issue (ROM is byte-identical to v6.0; host_buffering and a pristine
image made no difference). It is the MS-DOS **F5/F8 startup-key wait** colliding
with the harness's auto-Enter injection. Add **`SWITCHES=/N`** as the first line of
CONFIG.SYS to disable the F5/F8 wait and MS-DOS 6.22 boots + runs AUTOEXEC.BAT
cleanly on the ami286. (Supersedes the earlier "MS-DOS won't boot / env-blocked"
note — that was wrong.) The "does MS-DOS exec-child-while-DOS=HIGH hang?" experiment
is therefore runnable now (with SWITCHES=/N).

**8088/8086 validation (#69, done 2026-06-22) — profile `/tmp/xmm286xt`, machine
`glabios`.** GLaBIOS is an 8088 BIOS with NO CMOS (`nvrmask=0`), so it reads floppy
config straight from `86box.cfg` — none of the ami286/Pentium nvr-CMOS quirks above
apply. BUT its discrete XT FDC is **double-density only**: a 1.44 MB image →
"Disk Boot Fail" (period-correct; a real 8088 can't read HD media). Use a **720 KB**
floppy (`fdd_01_type = 35_2dd`). To build a bootable 720 KB DOS floppy on the host
WITHOUT an emulator/`SYS` step (and without needing a B: drive on the finicky AMI
286): `mformat -f 720` **without `-v`** (a volume label becomes root entry 0 → DOS
boot sector says "Non-System disk"), graft the real MS-DOS boot sector (JMP `0x00–02`
+ code `0x3E…` from `msdos622.img`, keep mformat's `0x03–0x3D` BPB), then `mcopy`
IO.SYS, MSDOS.SYS, COMMAND.COM **first/in order** (IO.SYS must be root entry 0 at
cluster 2). Result: `ck_cpu_type()==0`, `xmscheck` 8086 branch 4/4 (no HMA, no EMB,
UMB-only), driver loads via `DEVICE=` without faulting. Note the XT reports garbage
"Extended mem = 65535 KB" (no INT 15h/88h, no RTC) — which is exactly why
`xms_driver_init` gates HMA/EMB on the mover's `GXFER_F_OVER1MB` reach, not the
BIOS size byte. The resident `xms_entry` push/pop (was PUSHA/POPA, 186+) is covered
on 386 by the XMSTools regression; device-init push/pop covered on 8088 by the load.

**glabios EMS boot needs ~60s EMULATED, not 30s (bit me 2026-07-02).** A full
`DEVICE=XMMX86.SYS` + EMSPROBE + `MEM` boot on the `/tmp/xmm286xt` glabios profile
reaches the postcard stream only around t=55-60s emulated. A `timeout -s KILL 30`
kills it mid-COLD-boot — the stderr shows GLaBIOS "Boot [COLD] / FDD [1]" repeating,
0-non-blank screens, and ZERO `[POST80]` lines, which LOOKS like a broken harness
or bad card cfg but is just too short. Use **`timeout -s KILL 60`**; confirm success
by "Starting MS-DOS..." + the `[POST80]` stream appearing. (The binary still HAS
postcard support — `strings … | grep 'POST80 %02X'` — even though it also emits the
other project's SCREEN DUMP/BDA/CPU diagnostics.) The always-compiled EMS cards
validated this way (2026-07-02): `ems5150`, `ev165a`, `ev159`, `lotechems`, `iab`,
plus `rampage` (AST RAMpage/XT) and `brxt` (BocaRAM/XT). **AST `rampage` gotcha:** it
has a conventional-backfill `start` switch — set **`start=0`** for EMS-only, else on
640K glabios it maps RAM over the F000 BIOS ROM and bricks the machine (basemem=0KB /
biosROM=FF / CS=FFFF). See [[xmm286-emulator-board-model]].

**XMSTools (Baron-von-Riedesel) are 386-ONLY — useless on the 286.** They use 386
instructions pervasively (`movzx eax,al`, `shl edx,1`, `lea edx,[edx*4+edx]`,
`push/pop edx`, the `.386` directive). On the ami286 the first tool (XMSALLOC)
triple-faults → reboot loop, with BOTH XMM286 and MS-DOS HIMEM.SYS (driver-
independent → it's the tool, not the XMM). So XMSTools CANNOT validate XMM286's 286
path; they'd need a 386+ rig (the p65up5 Pentium board), where XMM286 uses its
unreal mover (not the 286 LOADALL). XMM286's 286 path is already validated by
xmscheck (on-hardware A20/HMA/EMB/LOADALL round-trip) + the LOADALL self-test.
Built: JWasm v2.21 + the 10 XMSTools .exe at /tmp/XMSTools.

**Headless-bootable Headland/286 machine — `quadt286` (2026-07-02, for chipset-EMS RE):**
hunting a 286 that boots headless WITHOUT the keyboard-injection patch, found **`quadt286`
([GC103] Quadtel 286 clone) BOOTS HEADLESS to DOS** — its **Quadtel Enhanced 286 BIOS
3.04.02 resumes on "CMOS checksum bad" after a timeout** (auto-continues to the floppy),
unlike AMI which loops at its setup menu forever. So the headless-286 options are now
**`ibmat` (IBM AT, menu-less) OR `quadt286` (Quadtel, resume-on-timeout)**; both need no
injection. Profile `/tmp/xmm286ht`; ROM from 86Box/roms `machines/quadt286`
(QUADT89H/L.ROM, two 32K halves via `gh api … | base64 -d`); `gfxcard=cga`, mem 2048,
same 720K basesys.img graft recipe (mcopy CONFIG.SYS/AUTOEXEC + fdd_host_buffering=0 →
RESULT.TXT write-through). **`ama932j` ([HT18] Arche AMA-932J) is AMI-headless-BLOCKED**
(forced Standard CMOS Setup, no timeout-resume — same class as ami286; needs a seeded
valid `ama932j.nvr` or the injection patch). This unblocks **Headland chipset-EMS
validation** (the HT12/HT18 `EMIT_INDEX_DATA` RE target): 86Box `src/chipset/headland.c`
wires the EMS mapper at **I/O 0x1EC–0x1EF** (64 page regs; CRI=HT18+), so the round is
validatable — but HT12MM.SYS says "Invalid hardware" on GC103 (it wants HT12/HT18), and
its native HT18 board is the AMI-blocked `ama932j`, so the positive page-map needs the
seeded HT18 CMOS or a direct 0x1EC-poke on quadt286. Details in repo `docs/re/headland-ht12.md`.
