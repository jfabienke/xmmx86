# UMB_DRVR.SYS 5.22 — chipset shadow-RAM UMB register catalog

_Reverse-engineered 2026-07-03 22:49 CEST from UMB_DRVR.SYS 5.22 (C. Blum, 1992). Interoperability
RE of hardware register facts (EU SW Directive Art. 5–6); the binary stays gitignored, this factual
catalog is the tracked artifact. Per-chipset detail in `re/cNN-*.md`. NEAT/SCAT in `RE_FINDINGS.md`._

19 `/C=NN` handlers, dispatch table @0x01AB, handler block 0x10EB–0x36E5 (0x36E6 = EOF, confirmed).
Every port/register/detection/teardown value below is CONFIRMED with a cited disasm offset in the
per-chipset record; per-bit field *meanings* are INFERRED from mask arithmetic + the vendor DOC.

## The big finding: it's not 19 models, it's 7 access categories

Our `ck286.c` originally assumed the C&T `OUT 22h,index / IN/OUT 23h,data` model (NEAT, SCAT). The
sweep showed every other chipset is a variation on a **small set of access mechanisms** — so a
parameterized `chipset_ops` (port pair + register map + detect predicate) covers most of them, and
only a few outliers need a bespoke access primitive. **FINAL: all 15 `/C=02–18` families lifted across
7 distinct transport categories** (`ck286.c` + `ck_shadow.c`); see the implementation status below.

| Class | Access mechanism | Chipsets (`/C=`) | Transport |
|-------|------------------|------------------|-----------|
| **A** | `0x22` idx / `0x23` data (C&T-standard) | 01 NEAT, 03 Forex, 04 C&T-386, 05 SCAT, 06 ETEQ, 11 Zymos*, 18 SiS-401 | byte index/data |
| **B** | `0x22` idx / **`0x24`** data | 07 C&T-28x, 08 OPTi-496, 09 OPTi-391/493, 14 SiS-382 | byte index/data |
| **C** | **`0xEC`** idx / **`0xED`** data (+ `0xFB/0xF9` WP toggles, `0xE8/0xEA` engine) | 12 VLSI SCAMP, 13 VLSI TOPCAT, 15 SUNTAC | byte index/data |
| **D** | `0x22`/`0x23` + **index-`0x83` 2-access auto-advance window** (Reg00/Reg01) | 17 SiS 85C310 (86Box `sis_85c310.c`; earlier "0x92" was A20, not config) | bespoke window |
| **E** | exotic — two distinct transports | 02 VLSI-20x (`0x9F` single, 8×-arm, 1×16-bit reg); 10 OPTi-682 (nibble-split EISA `0xC36–0xC3F`) | 2 bespoke |
| **F** | **`0x26` addr / `0x24` data, 16-bit WORD bus** (address-mapped config space + page-descriptor table) | 16 TI TACT83442 | word bus |
| **—** | none (BIOS pre-enabled + RAM probe) | 00 | trivial fallback |

So **7 transports**: A/B/C are byte index/data on 3 port pairs; D and F are single bespoke protocols;
E holds two unrelated exotics (`0x9F` 8×-arm and the EISA nibble bank). TACT (**F**) was the only family
that required a genuinely new access class — a 16-bit word bus with `io_read_word`/`io_write_word`
primitives — every other `/C=` reused an existing transport.

*Zymos /C=11 keeps the 0x22/0x23 transport but wraps writes in a lock reg (0x10) and packs shadow+WP
as 2-bit-per-16K-segment fields (0x42–0x45) + a remap nibble (0x46) — class-A transport, own map.

## Master table

| `/C=` | Family / chips | CPU | Port | Detect (offset-cited in record) | Shadow-enable reg(s) / gran. | Write-protect | DRAM relocation | Class |
|------|----------------|-----|------|-------------------------------|------------------------------|---------------|-----------------|-------|
| 00 | None (BIOS shadow) | all | — | — (RAM probe only) | BIOS-preconfigured | — | — | — |
| 01 | C&T NEAT 82C211/212/241 | **286** | 22/23 | RB1 bits2,3 set; RB3=0 | RB4 0x68, RB5 0x69 / 16K | RB1 0x65 / 64K | RB7 0x6b bit6 UMAREL, INT15h-gated | A |
| 02 | VLSI VL82C201-204 | **286**/386SX | **9F** | 2 equal bytes; (x&0303)=0, (x&C0C0)=C0C0 | AH byte = per-64K | AL byte = per-64K | none (doesn't steal RAM) | E |
| 03 | Forex FRX36C300 | 386DX | 22/23 | reg09 {b7=1,b6=1,b5=0} | reg 0x0B / 32K(C-E)+64K(F) | global R/W | A000/D000→top, INT15h ±128K | A |
| 04 | C&T 82C302/307/311/351 | 386DX | 22/23 | reg09 b2,b3=0; reg0D=0xFF | 0x0D/0x0E/0x0F / 16K active-low | reg 0x09 / 64K | none (pure shadow) | A |
| 05 | C&T SCAT 82C235/836 | **286** | 22/23 | ver reg 0x40; 0x48≠FF | 0x4B/0x4C / 16K | reg 0x49 / 32K | 0x4E ext-boundary (read-only) | A |
| 06 | ETEQ 82C491 Cougar II | 386DX/486 | 22/23 | reg12 bits1,3 (0x0A) | 0x13/0x14 / 16K | reg 0x12 / 64K | reg15 b5 D/E→top | A |
| 07 | C&T 82C281/282/283 | 386SX | **22/24** | reg11 b3=0 | 0x12/0x13 / 16K | reg 0x11 / 64K | reg11 b7 D/E remap | B |
| 08 | OPTi 82C496 | 386DX/486 | **22/24** | reg32 b3=0 + config walk | 0x32-0x35 / 16K | 64K | D/E shadow loses 256K ext | B |
| 09 | OPTi 82C391/82C493 | 386DX/486 | **22/24** | reg26 b6=0 | 0x22/0x23/0x26 / 16K | 64K | none | B |
| 10 | OPTi 82C682 (EISA) | 386DX/486 | **C36-C3F** | nibble-pattern gates | nibble 0x3=en, 0x7=en+RW | AND-clear mask | — | E |
| 11 | Zymos e88C311/e88C411 | 386DX/486 | 22/23 | reg46 nibble ∈ set | 0x42-0x45 / 2-bit×16K | packed in 0x42-45 | reg46 nibble / 64K | A′ |
| 12 | VLSI SCAMP VL82C310/311/311L | **286**/386SX | **EC/ED** | reg0 &0xF8 = 0xD0 | 0x0E-0x11 bitmap / 16-32K | reg14 b7 mode + out FB/F9 | 1-4MB exact, INT15h | C |
| 13 | VLSI TOPCAT VL82C320/330 | **286**/386SX | **EC/ED** | reg0 &0xEC = 0xE0 | 0x0F-0x12 / 24×16K | reg14 b7 + out FB/F9 | reg0B + E8/EA engine | C |
| 14 | SiS 82C382/482 | 386DX/486 | **22/24** | structural (no magic ID) | 0x12/0x15 / 16K | reg11 b7 | reg10 D/E remap | B |
| 15 | SUNTAC ST62C241/251 | **286** | **EC/ED** | reg0 = 0x12 or 0x20 | 0x10-0x17 8-page / 16K | 0x0a/0x0b / 16K | reg06 EMS-mode gate (refuses) | C |
| 16 | TI TACT83442 | 386SX/DX/486 | **26/24 word** | reg0&0x0FFF=0; 0xFF low=0x24; (r6\|r7)&0x5555=0 | 0x8000-range descriptor (present\|page); 16K x12 C0000-EFFFF | 0x0006 per-16K (clear=RW) | 0x0002 b15 remap un-gate | **F** |
| 17 | SiS 85C310 | 386DX | 22/23 **+0x83 win** | reg03 b6=0 | reg 0x83 window (16K per DOC+RE; 86Box models coarse 64K/128K) | global (Reg00 b1 wr / Reg01 b6 rd) | remap-removal path | D |
| 18 | SiS 85C401/82C401 | 486 | 22/23 | reg0 b7,b6; reg62 gate | 0x62/0x63 / 32K | global | none | A |

## What's worth lifting into xmmx86 (ranked by value)

xmmx86's chipset-UMB path is **real-mode shadow-RAM** (286-first; no CPU paging). Every handler here
is pure shadow-RAM — even the 386/486 parts drive shadow registers, not paging — so all are
architecturally liftable. Ranked by payoff:

1. **Class C — VLSI SCAMP/TOPCAT + SUNTAC (`/C=12,13,15`)** — the highest-value new work. **Three
   286/386SX-class families** behind **one new `0xEC/0xED` helper** + a reg-0 signature that cleanly
   distinguishes SCAMP (`&0xF8==0xD0`) / TOPCAT (`&0xEC==0xE0`) / SUNTAC (`==0x12|0x20`). VLSI SCAMP
   is a very common 286/386SX chipset — this is the biggest real-hardware coverage gain. Caveats:
   the global-WP is an out-of-band `0xFB`/`0xF9` toggle (not a per-region reg), and TOPCAT has a
   separate `0xE8/0xEA` remap engine — model WP-mode via reg14 b7 as the driver does.
2. **Class B — `0x22/0x24` (`/C=07,08,09,14`)** — cheapest: our existing C&T helper + a **data-port
   parameter** (0x23→0x24) covers four more families (C&T 82C28x, OPTi 496/391/493, SiS 382/482).
   Nearly free once `chipset_ops` carries the data port.
3. **Class A register maps (`/C=03,04,06,11,18`)** — same transport we have; each is just a new
   register-map struct (detect predicate + shadow/WP/remap indices). Zymos `/C=11` also needs the
   lock-reg-0x10 bracket + 2-bit-packed field decode.
4. **`/C=00` None** — a trivial, valuable **fallback**: when no chipset is recognized, probe whether
   BIOS already left shadow R/W-enabled and, if so, hand those 16K blocks to the UMB pool. Zero risk,
   catches machines whose BIOS Setup already did the work.
5. **Class D/E (`/C=02,10,16,17`)** — bespoke primitives, lower priority. Notable only if we hit that
   specific silicon: Zeus dual-data window (17), VLSI-20x 8×-write single-reg (02, but it *is* 286),
   nibble-EISA (10), TI word/descriptor-table (16).

## Cross-cutting design notes for the `chipset_ops` refactor

- **Parameterize, don't branch**: a descriptor = `{idx_port, data_port, detect_fn, shadow_regs[],
  wp_regs[], remap_handling, granularity}`. Classes A+B collapse into it directly; C adds an alt
  port pair + the FB/F9 WP side-channel; D/E stay bespoke.
- **Detection is a per-chipset predicate on a signature register** — mirror the driver's exact test
  (offset-cited per record). Several have NO magic ID (04, 08 use structural config-consistency
  walks; 14 is purely structural) — those must stay conservative / low-priority in an auto-probe
  order to avoid mis-ID.
- **The DRAM-relocation step recurs** (03 A000/D000→top ±128K, 06 reg15 b5, 07 reg11 b7, 08 loses
  256K, 11 reg46, 12/13 exact-MB, 01 UMAREL): shadowing the D/E region often costs extended memory
  by tearing down a top-of-RAM remap. This is exactly the "backing" nuance the NEAT RB7 dig surfaced
  — the reference driver **reads INT 15h AH=88h and gates the remap teardown on it**. Any lift must
  carry this policy or risk either RO shadow or silently eating extended memory.
- **Two-phase apply is universal**: open (ROM/write-enable) → copy ROM→shadow → protect+enable. Our
  ck286 does the open/enable; the copy step (call 0xfd2/0xdef in the driver) is what makes shadow
  contain the real ROM image before locking — relevant if we ever shadow ROMs vs. just claim empty UMA.
- **Granularity varies** (16K most; 32K SCAT-WP, SiS-401, some VLSI; 64K WP on several) — the
  descriptor must carry both shadow-enable and write-protect granularity independently.

## Implementation status — ALL 15 `/C=02–18` families LIFTED (updated 2026-07-06 11:35 CEST)

**Complete.** All 15 shadow-capable handlers are lifted into the driver's `chipset_ops` table via a
generic per-region shadow engine (`rampage-jit/ck_shadow.c`) plus, for the exotics, bespoke access
primitives; NEAT/SCAT keep their own proven ops in `ck286.c`. All are CHIP-opt-in and VERIFY-gated (a
wrong INFERRED map yields 0 UMBs, never corruption). Host-tested (`test_ck286.c`, **149 checks**).
`/C=00` is the trivial BIOS-shadow fallback (a provisioning-path branch, not a chipset_ops).

| `/C=` | Chipset | Class | Status | Notes |
|------|---------|-------|--------|-------|
| 01 | C&T NEAT   | A | **LIVE** | own ops (validated model) |
| 05 | C&T SCAT   | A | **86Box-PROVEN** | own ops; chipset UMBs proven R/W on deskmaster286/SCAMP boxes |
| 04 | C&T 82C30x | A | **LIVE** | generic engine, enable CONFIRMED, WP skipped |
| 03 | Forex      | A | **LIVE** | generic + global ROM-open thunk |
| 06 | ETEQ 82C491| A | **LIVE** | generic engine |
| 18 | SiS 85C401 | A | **LIVE** | generic engine, per-32K |
| 11 | Zymos e88C | A′| **LIVE** | packed2 + config-lock, weak detect (last) |
| 07 | C&T 82C28x | B | **LIVE** | 0x22/0x24 |
| 08 | OPTi 82C496| B | **LIVE** | structural detect |
| 09 | OPTi 82C391| B | **LIVE** | C/D window only |
| 14 | SiS 82C382 | B | **LIVE** | structural detect |
| 12 | VLSI SCAMP | C | **86Box-PROVEN** | 2-bit packed; +REMP384(0x03 b4) un-gate — 6/6 C/D R/W UMBs on cmdsl386sx25 |
| 13 | VLSI TOPCAT| C | **LIVE** | 2-bit packed; shares REMP384 un-gate (same 0x03 gate) |
| 15 | SUNTAC     | C | **LIVE** | master+protect, best-effort |
| 17 | SiS 85C310 | D | **LIVE** | index-0x83 2-access window (Reg00/Reg01); host-golden |
| 02 | VLSI-20x   | E | **LIVE** | bespoke `0x9F` 8×-arm single 16-bit reg; host-golden (VEMM.ASM-matched) |
| 10 | OPTi-682   | E | **LIVE** | bespoke nibble-split EISA `0xC36-0xC3F`; datasheet-CONFIRMED nibble states |
| 16 | TI-83442   | **F** | **LIVE** | word bus `0x26/0x24` + descriptor table; 2-witness (UMB_DRVR + Mylex BIOS), host-golden |
| 00 | None       | — | n/a | BIOS-shadow + RAM probe; provisioning-path fallback |

Detection order: strong specific signatures first; the structural-only OPTi/SiS and the weak Zymos
detectors last so they cannot pre-empt a specific match. TACT (`/C=16`, Class F) is ordered after the
byte `0x22/0x24` probes so a real Class B chipset always matches first.

### Footprint (2026-07-06)

- **Source**: `ck_shadow.c` 806 code lines (engine + 15 `/C=` families, 7 transports); `ck286.c` ~660
  (detection table + 7 native 286 ops); `ck_io.c` ~250; `ck_hal.h` 126 → **~1720 code lines** total (tokei).
- **Binary — 0 RESIDENT bytes.** The whole chipset subsystem builds into `eng_chip.bin`, an INIT-only
  blob reclaimed after `chipset_umb_provision()` runs, so it costs the resident driver nothing (lean
  `NOCHIP=1` stays byte-identical 21400 B / sha `1db1a8fad48b3c9f`).
- **Transient INIT blob = 8504 B**: `_TEXT` 6600 B code + `CONST/CONST2` 1855 B (the 22 `ops` structs,
  name strings, register tables) + `_DATA` 48 B + `_BSS` 520 B (runtime scratch). Detection + shadow
  engine (`ck286`+`ck_shadow`) ≈ 6 KB of that; provisioning glue (`chipset_umb` 1.4 KB, `umamap` 360 B,
  `uma_io` 49 B) + `ck_io` 611 B make up the rest. TACT added ~478 B to the blob, 0 to the resident.

## Validation status

Decode is static (disasm + DOC + a 2nd witness where available). Live-86Box exercise so far: **NEAT
(`/C=01`), SCAT (`/C=05`), and VLSI SCAMP (`/C=12`)** — SCAT and SCAMP now proven R/W (SCAMP: 6/6 C/D
UMBs on `cmdsl386sx25` after finding+fixing the REMP384 gate; SCAT on deskmaster286). NEAT hit the
older 86Box UMA-DRAM-backing limitation. The remaining LIVE families are host-golden (register-file
sim) + real-iron-gated; `/C=16` TACT is the one family with **no emulator model at all** (86Box models
no TACT83000 machine), so it is host-golden + real-iron-gated only — the `uma_find` write/read-back
VERIFY is the safety backstop for every unproven map.
