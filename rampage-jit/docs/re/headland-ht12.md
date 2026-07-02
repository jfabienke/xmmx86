# Headland HT12 / HT18 chipset EMS — RE record

_Last updated: 2026-07-02 22:20 CEST · Status: **RE'd + IMPLEMENTED + VALIDATED (map primitive)** — `EMIT_INDEX_DATA` emitter family + `bd_probe_headland` auto-detection shipped (§9); the shipping emitter's map encoding is PROVEN on emulated silicon (`quadt286`, §8/§9). Full resident-driver e2e remains HT18-machine-gated (§5)._

Motherboard-chipset EMS for the **Headland Technologies HT12/A** (and register-compatible
**HT18**) 286 chipsets. Acquired as the strongest remaining candidate to finally justify the
declared-but-unimplemented **`EMIT_INDEX_DATA`** family — its register model is architecturally
distinct from the C&T 0x22/0x23 chipsets ([`ct-neat-82c631.md`](ct-neat-82c631.md),
[`ct-scat-82c235.md`](ct-scat-82c235.md)).

## 1. Provenance & legality

- **Source:** `https://www.dosdays.co.uk/media/headland/ht12/ht12.zip` (DOS Days). Alt driver `EMM286`/`LIMULATR.ZIP` also archived alongside.
- **Legal basis:** interoperability RE under EU Software Directive (2009/24/EC) Art. 6. Binary **gitignored**; findings tracked.
- **Acquisition date:** 2026-07-02.

## 2. Binary fingerprint (gitignored)

| | |
|---|---|
| Archive | `ht12.zip` (11,086 B, ZIP) → `artifacts/headland-ht12/` (+ `LIMULATR.ZIP`, 6,409 B, the EMM286 alt) |
| Driver | `HT12MM.SYS` — 11,761 B, dated 1991-02-13 |
| Doc | `HT12MM.TXT` — 8,618 B, dated 1991-03-08 |
| SHA-256 (SYS) | `e855a170a0bb72ae0f4b40f94981808cb577c0bd7e0799bc90660233dc4709cd` |
| Device name | `EMMXXXX0` |
| Banner | "HEADLAND HT12 Memory Manager Version 04.05.04 / Quadtel Expanded Memory Manager Version 4.00 (HT12 05.04)" · © 1989–1990 Quadtel |

## 3. First-look register model (from `HT12MM.TXT` + port scan — **[INFERRED]**, pending disasm)

- **Config ports:** dominant **`MOV DX,0x1ED` / `MOV DX,0x1EF`** (23× / 23×) — a distinctive I/O pair in the Headland `0x1Ex` range, **NOT** the 0x22/0x23 of the C&T chipsets. This is the novel model in the batch.
- **EMS 4.0 full:** contexts (map save/restore, ≤255), depth (≤32), Noshadow (converts 640K–1024K shadow RAM to EMS), `Extended=nnnn` (splits extended vs EMS), configurable Frame on a 16K boundary.
- **The open question that decides everything:** is the page **map** primitive `OUT 0x1ED,index / OUT 0x1EF,page` (a genuine **index/data map** → implements `EMIT_INDEX_DATA` at last), or is 0x1ED/0x1EF config/enable with the map through a separate window (→ another `chipset_enable` variant)? The doc doesn't say; only the disasm settles it. **This is the whole reason to RE HT12.**

## 4. Emitter-family mapping — **RESOLVED: index/data map** (§8 poke settled the fork)

- ✅ **Index/data map [CONFIRMED]:** the first real `EMIT_INDEX_DATA` implementation — `frag/idx2.asm`
  sentinel (`OUT mar_port,slot` / `OUT data_port,mr`, IF-preserving), `mkfrag` FRAGS+ROLES
  (`R_MAP_INDEXDATA`/`R_UNMAP_INDEXDATA`), `VID_PORT_HL_*`/`VID_HL_*`, the six-switch `board.c` dispatch —
  full new-family touch list per ADD_A_BOARD.md §"New family". Shipped: see §9.
- ~~config + window~~ — ruled out: `0x1EE`/`0x1EC` **is** the page-map (MAR select + map-register word);
  `0x1ED`/`0x1EF` is the config/enable CRI (§8).

## 5. Validation outlook — **GATING EXPERIMENT: PASS** (2026-07-02)

**Verdict: a Headland RE round is validatable end-to-end on 86Box** (unlike the host-golden-only NEAT).
Evidence, strongest first:

1. **Emulator source is definitive [CONFIRMED].** 86Box `src/chipset/headland.c` (GitHub master) *does*
   implement the EMS page mapper: `io_sethandler(0x01ec, 4, …)` → **0x1EC** = EMS page-reg data
   (`ems_mr[ems_mar&0x3f].mr`), **0x1EE** = MAR (page selector), **0x1ED/0x1EF** = config-register
   index/data (CRI). 64 page registers across two banks; `hl_ems_update()` / `set_global_EMS_state()`
   map 16 KB pages into 0x40000–0xFFFFF. EMS present on **GC103/GC113/HT18/HT21**; the CRI (driver-driven
   EMS enable) is **HT18+** (`HEADLAND_HAS_CRI`). The driver's 0x1ED/0x1EF (§3) hits exactly these ports.
2. **Headless Headland harness proven.** Profile `/tmp/xmm286ht`, machine **`quadt286`** ([GC103] Quadtel
   286 clone) **boots headless to DOS** (`A:\>`) under our harness — the Quadtel BIOS 3.04.02 *resumes on
   CMOS-checksum-bad after a timeout*, so no keyboard injection is needed. This removes the "can we run a
   test on a Headland machine at all" risk. ROM: 86Box/roms `machines/quadt286` (QUADT89H/L.ROM).
3. **HT12MM executes + live-probes on emulated silicon.** Loaded via CONFIG.SYS on `quadt286`, HT12MM
   prints its banner ("Quadtel EMM v4.00 (HT12 05.04)") and then **"Invalid hardware for memory manager"**
   — i.e. it *ran on the emulated machine and read real chipset register state*, correctly rejecting the
   GC103 because HT12MM targets the **HT12/HT18 (CRI)** class, not the earlier GC103.

**The one remaining gap for a POSITIVE vendor-driver map** is a driver↔machine pairing artifact, not a
Headland-validatability issue: HT12MM's native target is **HT18** (`ama932j`, Arche AMA-932J), but that
board's **AMI BIOS blocks headless boot** — fresh/invalid CMOS force-enters "Standard CMOS Setup" and the
AMI BIOS (unlike Quadtel) does **not** resume on timeout, so it loops without the keyboard-injection patch
our 86Box build lacks. Two RE-round paths to close it: (a) seed a valid `ama932j.nvr` (valid CMOS ⇒ AMI
skips setup ⇒ HT12MM installs on its native HT18 ⇒ EMS appears), or (b) a direct **0x1EC–0x1EF register
poke** COM on the already-bootable `quadt286` (GC103, non-CRI enable path from `headland.c`) — which is
exactly what our future emitter would do. Either yields the positive page-map on emulated Headland silicon.

## 6. Open gates — **ALL CLOSED** (§8/§9)

1. ~~Disassemble the 0x1ED/0x1EF sequence → settle map-vs-config~~ → **DONE (§8): the map is index/data
   (`0x1EE` MAR select / `0x1EC` map-register word); `0x1ED`/`0x1EF` is the config/enable CRI.**
2. ~~Page encoding: width, enable bit, unmap value, per-window register numbering~~ → **DONE (§8/§9):
   16 KB pages; `mr` bit9 = per-page enable; byte write ORs `0xFF00`, word write is clean; unmap = `mr=0`;
   64 page-registers (slot = `((frame_lin≥0xC0000 ? frame_lin−0x20000 : frame_lin)>>14)−16`, D000→slot 28).**
3. ~~Mirror the driver's Headland-detect for `bd_probe`~~ → **DONE (§9): `bd_probe_headland` (CRI enable →
   map window-0 slot → frame round-trip), host-simulated + tested.**
4. ~~Confirm 86Box Headland EMS-mapper wiring~~ → **DONE (§5/§8): validatable, PASS — positive page-map demonstrated.**

## 8. Validation — POSITIVE MAP PROVEN (2026-07-02, `quadt286`/GC103 direct poke)

The HT18 vendor-driver path (`ama932j`) is AMI-headless-blocked (§5), so I validated the emulated Headland
EMS mapper **directly** on the bootable `quadt286` (GC103) with a freestanding poke
([`../../tools/headland_emspoke.asm`](../../tools/headland_emspoke.asm)) that drives the exact register
primitive `EMIT_INDEX_DATA` will emit. Sequence (grounded in 86Box `headland.c` decode — all `[CONFIRMED]`):

- **Enable:** `OUT 0x1EF, 0x02` → `cr[0]=0x62` (bit1 EMS-enable; bit0=0 → bank 0). On GC103 the `0x1EF`
  config-data write is **not** `has_cri`-gated and `dev->cri` defaults to 0, so it lands in `cr[0]`; on
  HT18 the driver first does `OUT 0x1ED,0` to select `cr[0]` via the CRI. `cr[0]` inits to `0x04` (EMS off).
- **Select slot:** `OUT 0x1EE, 28` → MAR = page-register 28 (bank 0) → UMA base `(28+16)<<14 + 0x20000` = **0xD0000**.
- **Map page:** `OUT 0x1EC, 0x01` → `mr=0xFF01` (byte write ORs `0xFF00`, so bit9=`0x200` per-page-enable is set;
  phys = `(mr&0x1F)<<14 + bank_base[2]` = `0x4000 + 0x100000` = `0x104000`).
- **Result:** `B=FF  A5>A5  5A>5A  OFF>FF : PASS` — `0xD0000` reads open-bus (`FF`) with EMS off, faithfully
  tracks byte writes (`A5` then `5A`) once mapped, and reverts to open-bus when EMS is disabled (`OUT 0x1EF,0x00`).

**Conclusion:** 86Box decodes the Headland EMS map registers, so `EMIT_INDEX_DATA` (map = `OUT 0x1EE`,slot /
`OUT 0x1EC`,page; enable = `OUT 0x1EF`,cfg) is a genuine, end-to-end-validatable map primitive. This settles
the §3 map-vs-config question: **the map IS index/data (`0x1EE`/`0x1EC`); `0x1ED`/`0x1EF` is the config/enable CRI.**

## 9. Implementation status — SHIPPED (2026-07-02)

The full `EMIT_INDEX_DATA` emitter family + auto-detection are implemented, host-tested, and the shipping
emitter's encoding is validated live on emulated Headland silicon.

- **Descriptor:** `board_headland_ht18` — `EMIT_INDEX_DATA`, data base `0x1EC`, frame `D000`, 4 windows,
  max_page 63, `BUS16_FALLBACK` (byte + word I/O). `board.c`/`board.h`.
- **Emitter family** (commit `6a9fa62`): `frag/idx2.asm` (17-byte template, IF-preserving), `mkfrag.py`
  FRAGS+ROLES, `board.c` `VID_PORT_HL_MAR`/`VID_HL_MARVAL`/`VID_PORT_HL_DATA`/`VID_HL_PAGE`/`VID_HL_UNMAP`
  + `headland_base_slot()`/`headland_mr()` helpers + the six-switch dispatch. Uses the **word write**
  (`OUT 0x1EC,mr` 16-bit) for a clean `mr` (no `0xFF00` OR). Goldens in `test_frag_parity.c`
  (`g_headland_map`/`g_headland_unmap`, w1/p63) — fragment goldens **45/0**.
- **Live emitter validation:** [`../../tools/headland_emit_validate.asm`](../../tools/headland_emit_validate.asm)
  drives the *shipping* emitter's word-write encoding (CRI enable + `OUT 0x1EE,28` + `OUT 0x1EC,0x0301` map /
  `OUT 0x1EC,0x0000` unmap) on `quadt286` → `EMIT B=FF  A5>A5  5A>5A  OFF>FF : PASS emitter maps`. So not just
  a hand-poke (§8) but the emitter itself maps a page.
- **Auto-detection** (commit `7d0437e`): `bd_probe_headland` (CRI enable → map window-0 slot via a byte write →
  frame round-trip → disable), wired into `bd_probe` (`EMIT_INDEX_DATA` branch) + last in the `bd_detect`
  table (disjoint `0x1EC–0x1EF` ports + frame-round-trip gate ⇒ no earlier family false-matches). Host-sim
  `cksim_headland_install` in `ck_io.c` models cr0/CRI + MAR + the `mr` map registers + frame backing;
  `test_board_detect.c` covers present/absent/no-false-detect/eligibility/`bd_detect` — board recognition **60/0**.
- **Gates:** full host suite **0 failed**; DEFAULT build **byte-identical** (21400 B / `1db1a8fad48b3c9f` — board
  work is descriptor-driven, so the default engine is untouched); EMS=1 target build links.
- **Remaining (not this round):** full resident-driver e2e (driver installs, provides EMS) needs a
  keyboard-injectable **HT18** machine — the AMI-BIOS Setup-menu wall blocks `ama932j`/`ama932j`-class profiles
  headless (§5). The map primitive is proven; the provider-over-Headland smoke is HT18-machine-gated.
