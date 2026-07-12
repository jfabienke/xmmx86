---
name: xmm286-umbdrvr-catalog
description: RE catalog of all 19 chipset shadow-RAM UMB handlers in UMB_DRVR.SYS 5.22 — access-class taxonomy + what to lift into ck286
metadata: 
  node_type: memory
  type: reference
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

Full RE of UMB_DRVR.SYS 5.22 (C. Blum 1992; DOS char dev `$UMBXXX0`, 14054 B) — Christopher Blum's
shadow-RAM→UMB driver spanning **19 `/C=NN` chipset handlers**. Done 2026-07-03 via 6 parallel agents.
Dispatch table @0x01AB (19 LE words = handler offsets); handler block 0x10EB–0x36E5 (0x36E6=EOF).
Interop RE of hardware register facts (EU SW Directive Art. 5–6); binary gitignored, catalog tracked.
Artifacts: `scratchpad/umbdrvr/UMBDRVR_CATALOG.md` (master table + ranked lift plan) + `re/cNN-*.md`
per-chipset records (every port/reg/detect/teardown CONFIRMED w/ cited offset; bit meanings INFERRED).
Extends [[xmm286-chipset-umb]] (NEAT/SCAT were the 2 already-RE'd reference examples).

**KEY FINDING — it's not 19 models, it's ~5 ACCESS CLASSES**, so a parameterized chipset_ops
(port pair + register-map + detect predicate) covers most; only 3 outliers need bespoke primitives:
- **Class A** = `0x22`idx/`0x23`data (C&T-standard, = our ck286 today): /C=01 NEAT, 03 Forex, 04 C&T-386,
  05 SCAT, 06 ETEQ-491, 11 Zymos*, 18 SiS-401. *11 keeps transport but lock-reg 0x10 + 2-bit-packed shadow/WP 0x42-45 + remap nibble 0x46.
- **Class B** = `0x22`idx/**`0x24`**data: /C=07 C&T-28x, 08 OPTi-496, 09 OPTi-391/493, 14 SiS-382. **+1 param (data-port override) — cheapest lift.**
- **Class C** = **`0xEC`idx/`0xED`data** (+ out `0xFB`/`0xF9` global-WP toggles, `0xE8/0xEA` TOPCAT remap engine):
  /C=12 VLSI SCAMP VL82C310/311, 13 VLSI TOPCAT VL82C320/330, 15 SUNTAC ST62C24x. reg0 signature splits them
  (SCAMP &0xF8==0xD0, TOPCAT &0xEC==0xE0, SUNTAC ==0x12|0x20). **HIGHEST-VALUE new lift: 3 families, all 286/386SX-class, 1 new helper.**
- **Class D** = `0x22/0x23` **+ 2nd data port `0x92`**, two-level index (lock reg03→window 0x83): /C=17 OPTi 85C310 Zeus.
- **Class E (exotic)** = /C=02 VLSI-20x (single port **`0x9F`**, 8×-repeated-write, one 16-bit reg=AH shadow/AL WP; but IS 286);
  10 OPTi-682 (**nibble-split EISA `0xC36-0xC3F`**, 0x3=en/0x7=en+RW); 16 TI-83442 (**16-bit word, addr-mapped `0x26`/`0x24`**, per-16K descriptor table @chip 0x8000-0x83FF).
- **/C=00 None** = zero chipset I/O — RAM-probes BIOS-preconfigured shadow; trivial valuable FALLBACK.

**LIFT RANKING for xmmx86 (real-mode shadow-RAM, 286-first; ALL handlers are pure shadow-RAM, none use paging → all liftable):**
1. Class C 0xEC/0xED (VLSI SCAMP/TOPCAT + SUNTAC) — most real-HW coverage (SCAMP very common 286/386SX), 1 helper.
2. Class B 0x22/0x24 — 4 families nearly free once chipset_ops carries data_port.
3. Class A register maps (03/04/06/11/18) — new map struct each.
4. /C=00 BIOS-shadow fallback — zero risk.
5. Class D/E bespoke — only if that silicon shows up.

**Recurring nuances to carry on any lift:** (a) DRAM-relocation teardown — shadowing D/E often tears a
top-of-RAM remap and EATS extended memory; the driver reads INT 15h AH=88h and gates teardown on it
(same nuance as the NEAT RB7/UMAREL dig — see [[xmm286-chipset-umb]]). (b) two-phase apply: open→copy
ROM→protect+enable (our ck286 does open/enable; the ROM-copy is call 0xfd2/0xdef). (c) shadow-enable vs
write-protect granularity differ (16K common; 32K/64K WP on several) — carry both independently.
(d) several have NO magic ID (04/08 structural walks, 14 purely structural) → keep low in any auto-probe order.

Validation: static only. NEAT/SCAT are the sole 86Box-exercised ones (both hit the 86Box UMA-DRAM-backing
limit — machine-modeling gap, not driver bug). 0xEC/0xED VLSI class is the best candidate to validate next
if 86Box models a SCAMP/TOPCAT machine's shadow DRAM better than px286/deskmaster286 model NEAT/SCAT.

**LIFTED into the driver 2026-07-04 ("lift them all"), 4 commits on feat/board-re (fb47b7e Class A/B,
b2a5c23 Class C, 6f0283f Forex+Zymos, f39775d docs).** New `rampage-jit/ck_shadow.c` = a generic
per-region shadow engine: `shadow_desc_t` (idx/data ports + polarity flags) + a per-chipset `bits()`
callback (region→enable/rom/wp reg+bit) → shared `generic_shadow_set/get` RMW. Plus `packed2_set/get`
for the 2-bit-per-16K families. **12 chipsets now auto-detected+provisioned** (NEAT/SCAT keep own ops):
A/B via generic engine (04/03/06/18/07/08/09/14), C via packed2 (12/13) + bespoke SUNTAC (15), Zymos
(11) packed2+lock. Host-sim generalized: `cksim_set_ports(idx,data)` retargets the
register file (0x22/0x23 default → 0x22/0x24 → 0xEC/0xED). test_ck286.c = **91 checks** (detection +
RW/RO/DISABLED round-trips + float/empty-bus non-match). **Default resident BYTE-IDENTICAL 21400 B / sha
1db1a8fad48b3c9f preserved** (ck_shadow only enters the CHIP blob [now 6554 B, INIT-only] + host + tools,
not the default .SYS which links only ck_io). Everything CHIP-opt-in + VERIFY-gated (wrong INFERRED map →
0 UMBs, never corruption). Tracked catalog: docs/re/UMBDRVR_CATALOG.md + docs/re/umbdrvr-chipsets/*.md.
Detection order: strong signatures first, structural-only (OPTi/SiS) + weak Zymos last.

**SCAMP/TOPCAT 2-bit ENCODING CORRECTED 2026-07-05 (validated vs 86Box's SCAMP model).** 86Box DOES
model VLSI SCAMP (`src/chipset/scamp.c`; machines incl. `[SCAMP] Amstrad PC7286` (286), `dataexpert386sx`),
with WRITABLE shadow (reaches `MEM_READ_INTERNAL|MEM_WRITE_INTERNAL`) — unlike the NEAT/SCAT read-only wall.
Its config iface (`0xEC` idx / `0xED` data, `cfg_enable=1` at reset, `CFG_CAXS=0x0f`/`DAXS=0x10` 2-bit/16K)
matches our register addressing EXACTLY. BUT the 2-bit STATE encoding was INFERRED-wrong: `scamp_mem_update_state`
uses **bit0=write-internal (0x01), bit1=read-internal (0x02)** → field 3=R/W shadow, 2=RO (read shadow/write
ext), 1=read-ROM (dead UMB), 0=disabled. Our `packed2` wrote **RW=0b01** → on real SCAMP that's read-from-ROM
= a NON-FUNCTIONAL UMB. Host-sim missed it (self-referential). FIX (ck_shadow.c): added per-descriptor `enc`
to packed2_desc_t — `P2_ENC_WRRD` (SCAMP/TOPCAT: RW=3, RO=2) vs `P2_ENC_MAPWP` (Zymos /C=11 keeps its
INFERRED {map,WP}, untouched, no 86Box ref). test_ck286 goldens updated → **93/93**; full host suite green;
**default .SYS still byte-identical 21400/1db1a8fad48b3c9f** (CHIP-blob-only). **EMPIRICAL e2e still PENDING**:
every 86Box SCAMP machine hits a headless-boot wall — Amstrad PC7286 = integrated-video+FDC quirks;
dataexpert386sx = Award "CMOS checksum failure / Press F1 to RESUME" that the offscreen harness's Enter-inject
can't clear (award286.nvr checksum range rejected). Needs an F1-injection harness patch (src/unix) or a
per-machine valid CMOS. TOPCAT correction is by same-VLSI-family analogy (no 86Box TOPCAT model). Committed.

**HOST-GOLDEN POLICY OPENED 2026-07-05 — lift the exotic handlers even without a 86Box model, trusting
the driver RE.** User call: "we should be able to trust the UMB_DRVR implementation." So the 4 exotic
(02/10/16/17) become host-golden lifts (bespoke transport + cksim + goldens; validated vs register-level
sim, NOT silicon). **/C=02 VLSI VL82C20x LIFTED + committed 2026-07-05 (7fc324a).** Bespoke: single 16-bit
reg behind port 0x9F via the VLSI "write byte 8× to arm" gate (`vl20x_read16/write16` static in ck_shadow.c
so CHIP-only). AH=enable per 64K / AL=WP per 64K (set=RW). Signature AH==AL & 0xC0C0 set & 0x0303 clear
(rejects 0xFFFF float). 64K granularity folded onto 16K API: C0000→seg bit2, D0000→bit3. cksim models port
0x9F (8×-arm SM + 16-bit reg). test_ck286 **105/105** (+12). **Default .SYS byte-identical 21400/1db1a8fad48b3c9f**
(first tried the transport in ck_io.c → grew default; io primitives are always-compiled, moved to ck_shadow).
GOTCHA for the remaining 3: put bespoke transport in ck_shadow.c (CHIP-only), NOT ck_io.c; only host-sim
(#else-gated) + cksim_* seeds go in ck_io.c. **/C=10 OPTi 82C682 ALSO LIFTED + committed 2026-07-05
(c5a49cc):** EISA nibble bank 0xC36-0xC3F, region r's nibble at port 0xC36+r (independent latches), states
0x3=RO/0x7=RW(bit2=write)/0x8=disabled, C/D 8-region window, probe = word-tests 0x4444/0x0444 clear + bit1
nibble-walk (rejects 0xFF). test_ck286 **116/116**; default byte-identical.

**CROSS-REFERENCE CAMPAIGN DONE 2026-07-05 (4 agents; commit e4e4b7a code + 96fc7ab docs). Datasheets found
2 REAL BUGS in the just-lifted /C=02 + /C=10 — both SCAMP-class (RW UMBs would be non-functional) — now FIXED
+ datasheet-CONFIRMED:** (1) **/C=02 VL82C202** (1990 VTI Databook pp.4-118): WPR polarity was INVERTED (bit
SET=write-PROTECTED not R/W); port 0x9F + 64K + bit order + 8-write-unlock/9th=RER/10th=WPR all confirmed;
extra witnesses = VLSI's own VEMM.ASM source (documents the 0x9F gesture) + VOGONS t=81482 (VL82C202→170KB
UMBs). (2) **/C=10 82C682** (OPTi EISA Databook v1.3): nibble was bit0=RE/bit1=WE/bit2=CE/bit3=ROM → 0x3=RW
(we had RO), RO=0x1, WE=bit1 (we used bit2); bank is 10 independent 4-bit regs. Both now CONFIRMED, 116/116,
byte-identical. **/C=17 IDENTITY CORRECTED: it's SiS 85C310 (386DX), NOT "OPTi Zeus"** — UMB_DRVR.DOC header
"Silicon Integrated Systems"; 86Box models `sis_85c310.c`. Transport (0x22/0x23, idx 0x83), GLOBAL WP (reg100
b1 wr / reg101 b6 rd), 0x822=refresh-disable, remap-removal all CONFIRMED by all witnesses; **CONFLICT** on
granularity — DOC+RE say 16K (per-16K bitmap via port 0x92), 86Box models coarse 64K/128K + omits 0x92 → per-
16K bits still INFERRED. **/C=16 TACT83442 NOT lifting** — TI datasheet D3612 confirms ports 0x24/0x26+16-bit
+16K but the register VALUES are in User's Guide SRZU001 (not online); "chip-ID 0x24@0xFF" likely the I/O-base
reg default; no emulator/vendor witness = highest risk. **UMBPCI = PCI-era, disjoint** (no exotic witness);
real analogue = **HIRAM (JVP 1993, uwe-sieber.de)** — c't-lineage `.SCR` scripts independently confirm Class A
(SiS-401 0x22/0x23) + Class B (OPTi 3xx/4xx 0x22/0x24) w/ c't 3-4-7/93 cites; covers NONE of our exotics.
All artifacts under gitignored `artifacts/` (umbpci/ datasheets/ vendor-tsr/). **HIGH-VALUE FOLLOW-UPS:
VEMM.ASM (VLSI source, SCAMP unlock + 286 LOADALL mover ref), NEAT SETNEAT3.COM/QUICKSET.EXE (config-unlock
gestures + AA55 register-image ground truth), SCATEMM.SYS (0x4E EXTENDED_BOUNDARY for #126 RW-UMB DRAM reloc).**
**/C=17 SiS 85C310 LIFTED + committed 2026-07-05 (8117818)** after the SiS databook deep-read RESOLVED the
conflict: shadow is COARSE/GLOBAL (Reg00 b0=C-enable, b1=global-write-en, b3=128K→adds D; Reg01 b6=global-
read-en), NOT per-16K, and NO port 0x92 (0x92 = A20 in the driver, an RE misattribution). CONFIRMED by BOTH
the databook AND 86Box sis_85c310.c. ops_sis_85c310 exposes C/D 8-region window folded onto the coarse hw;
cksim models the idx-0x83 2-byte window + present-flag (absent→floats 0xFF); probe = reg03 b6 clear + window
responds, placed DEAD LAST (no chip-ID exists → best-effort + VERIFY-gated). test_ck286 **130/130**, byte-
identical. Also /C=02 refined to VLSI's uniform-IN read pattern (VEMM.ASM) + faithful 10-access sim counter.
**EXOTIC LIFTS COMPLETE except /C=16:** /C=02 /C=10 /C=17 all datasheet/emulator-CONFIRMED. **/C=16 TACT83442
still DEFERRED** — register values need TI User's Guide SRZU001 (not online); no emulator/vendor witness. Plus
optional /C=00 (BIOS-shadow probe fallback, zero I/O) — never started. **#7389 corroboration in [[xmm286-dma-nic]]:
VEMM.ASM shows VLSI's 286 mover uses pmode (INT-15h-87h)+8042-A20, NOT LOADALL — the 86Box hang is LOADALL-
specific.** Follow-ups DONE (binary RE via radare2, 2026-07-05, commit af57be9; records docs/re/vendor-tsr/):
**SCATEMM.SYS** — config model fully decoded (0x22/0x23, NO unlock; index table @0x6331 gives 0x48 ROM /
0x49 WP / 0x4A video-shadow / 0x4B-0x4C shadow-en / 0x4D size / 0x4E EXTENDED_BOUNDARY / 0x4F EMS). CONFIRMS
our ck286.c scat_shadow_set (0x49 clear for RW was right; 0x49 layout now CONFIRMED not INFERRED). **#126
RESOLVED — 0x4E NOT needed:** SCATEMM only READS 0x4E (BIOS SETUP writes it); I first hypothesized the
read-only wall was a 0x4E DRAM-relocation issue, but **86Box test (2026-07-05, scatwr.exe on deskmaster286
@4MB) disproved it** — shadow-enable (0x4B) + 0x4D nibble>=4 makes D0000 WRITABLE (w55->55/wAA->AA), 0x4E
left 00. Re-confirms the 2026-07-04 finding (commit 50d4559): SCAT R/W UMBs work with our existing
scat_shadow_set. Old read-only result was a NEAT-register (0x65-0x69) probe on a SCAT box. Refinement:
current 86Box scat.c DOES check WP 0x49 in the write handler (per-32K, set=blocked) so clearing it for RW is
necessary + our code does it. 0x4E decode tables (SCAT @0x6303 / SCATsx @0x6313) are valid SCATEMM RE but off
the writability path. No code change needed; CHIP flippable to default (verify-gated).
**NEAT SETNEAT3.COM/QUICKSET.EXE** — the "unlock gesture" DOESN'T EXIST: setup tools write extended-CMOS
(0x70/0x71 idx 0x41-0x53 + checksum 0x7E/0x7F + valid-flag 0x40 b7) then HARD-REBOOT so BIOS loads CMOS→chipset.
So our live 0x22/0x23 NEAT path needs NO unlock (CONFIRMED correct). #*.CFG images = 6B header + CMOS[0x00-7F].
Both records CONFIRM our runtime model; only remaining actionable item = the opt-in SCAT 0x4E RW-unblock (#126).

**WIRED into the INIT arbitration path 2026-07-04 (commit 2a3e5ab).** The path already reached all lifted
chipsets via the single `ck286_detect()` entry point — `chipset_umb_provision()` (CHIP-blob path the stub
far-calls before uma_find) + `mm_adapt_chipset` (derives MM_CAP_SHADOW from shadow_regions>0 → mm_arbitrate
routes UMB to any lifted chipset, no change). One real gap closed: both provisioning paths use region 0 =
C0000 ((seg-0xC000)/0x400); SCAMP/TOPCAT pack A/B first, so packed2 gained a `field_base` (SCAMP C0000=field4,
TOPCAT=field8) and are restricted to the CONFIRMED 16K C/D window (8 regions). test_chipset_umb.c drives
`chipset_umb_provision` e2e for Class B (82C28x 0x22/0x24) + Class C (SCAMP 0xEC/0xED) through the umamap
classifier (detect→shadow-enable empties→skip ROM). **CHIP stays build-gated/opt-in** — mechanism wired +
host-proven, but default-on waits on real-HW/emulator validation (same 86Box UMA-DRAM-backing wall). Still
NOT validated on real HW.
