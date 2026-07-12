---
name: xmm286-hma-budget
description: Measured HMA usage per DOS version (INT 2Fh 4A01h) — informs the HMA-carve vs UMB decision for XMM286
metadata:
  node_type: memory
  type: project
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

How much of the 64 KB HMA each DOS uses after `DOS=HIGH`, measured 2026-06-21 on
86Box via an `INT 2Fh AX=4A01h` probe (`hmamap.com`) with a minimal CONFIG.SYS
(`DEVICE=HIMEM.SYS` + `DOS=HIGH`, default BUFFERS). 4A01 returns BX=largest free
block, ES:DI=its start (ES=FFFF, so DI=kernel high-water).

| DOS | kstart (DI) | free (BX) | DOS uses | free pool |
|-----|------|------|------|------|
| MS-DOS 5.0  | 0xC3F0 | 0x3C10 (~15KB) | ~49 KB | reaches 0xFFF0 ceiling |
| MS-DOS 6.22 | 0xC7F0 | 0x3810 (~14KB) | ~50 KB | reaches 0xFFF0 ceiling |
| FreeDOS 7.10 +HIMEMX | 0xCE60 | 0x319F (~12.4KB) | ~52 KB | reaches 0xFFFF ceiling |
| MS-DOS 7.0 (Win95) | 0xCDD0 | 0x0240 (576B) | ~63 KB | gap only; TOP also used |
| MS-DOS 7.1 (Win98) | 0xE480 | 0x0240 (576B) | ~63 KB | gap only; TOP also used |
| FreeDOS 7.10 (no HIMEM) | — | 0 | private | no XMS/4A01 exposed |

Engine = ENG_END 0x30F4 = 12532 B (2026-06-22: deleted the INT 15h/87h BIOS
mover from gxfer.c + removed the running_high gate in fast_path_ensure, saving
256 B; was 0x31F4=12788). Now FITS the free HMA on ALL 286-era DOSes at default
buffers: 5.0 (~15K), 6.22 (~14K), AND FreeDOS+HIMEMX (12703 B, was 85 B short).
Win9x still leaves only 576 B. HMA-carve still dies if BUFFERS= is raised, and is
dead on Win9x -> UMB-at-INIT still preferred (politeness: don't hog the HMA pool). FreeDOS behaves like classic DOS
(pool to ceiling), NOT like MS-DOS 7.1 despite the matching "7.10" version string.
FreeDOS+HIMEMX (HimemX v3.40, 386+ only) measured on the Pentium board.

**Conclusion for the "allocate HMA from the start / carve the HMA, leave DOS its
known slice" idea:** only viable on MS-DOS 5.0/6.22 (the driver's real 286 target),
where DOS leaves ~14-15 KB free at the top reaching the ceiling — our engine
(~13 KB, ENG_END 0x31F4) *just* fits but sits inside DOS's 4A02 pool (must be
fenced) and consumes nearly all spare HMA. On Win95/98 (7.0/7.1, the 386+ world)
DOS fills the HMA to ~63 KB leaving only 576 B AND uses the top → carve is dead.
So HMA-carve is at best a tight 286-only fallback; **UMB-at-INIT (the committed
#67 path) is the better strategy** — roomier, no fight over the one scarce 64 KB.
See [[xmm286-loadhigh-design]].

Machine-independence CONFIRMED: 5.0/6.22 re-run on the Pentium matched the ami286
to within <=192 B (<=0.3% of HMA), both reaching the ceiling -- 5.0 Pentium
kstart=0xC330 (vs 0xC3F0), 6.22 Pentium kstart=0xC870 (vs 0xC7F0); deltas go BOTH
directions (RAM-dependent: 2MB vs 32MB), i.e. noise, not a trend. So the Pentium
7.0/7.1 numbers are valid stand-ins for any machine.

BUFFERS sensitivity (no safe envelope): re-run with BUFFERS=40 (default ~15)
collapsed free HMA to 5.0=0x0820 (2080 B) / 6.22=0x0420 (1056 B) — both lost
exactly 0x33F0 (13296 B = ~25 buffers x 528 B, all fitting in HMA, pool still to
ceiling). The 12788 B engine then misses by ~11 KB on both. BUFFERS= is the user's
CONFIG.SYS call, so HMA-carve has no reliable room even on its only candidates.

Caveats: kstart scales with BUFFERS=/FILES= (default here). 7.0/7.1 require 386+,
measured on the p65up5 Pentium board (HMA layout is DOS+HIMEM-set, not CPU). To
make FreeDOS comparable, reload it with HIMEMX/JEMMEX (not on the test floppy).
DOS images live in /tmp/xmm286vm (msdos500boot/622/700/710.img). See
[[xmm286-86box-isolation]] for the boot/CMOS harness.
