# /C=12  VLSI Technology SCAMP — VL82C310, VL82C311 (286/386SX), VL82C311L (286)

_RE of UMB_DRVR.SYS 5.22, handler 0x2506–0x277c. Last updated 2026-07-06._

> **✅ PROVEN R/W on live 86Box VLSI SCAMP (2026-07-06, `cmdsl386sx25` Commodore SL386SX-25,
> `scampwr.exe`).** Detection confirmed (reg0=0xD6, `&0xF8==0xD0`). **KEY FINDING — a global gate our
> host-golden model was missing:** `CFG_RAMMAP` (reg **0x03**) bit **4** `REMP384` remaps the top 384 KB
> to extended memory and, while set (it is on this machine: 0x03=0x35), forces ALL C0000-DFFFF shadowing
> external — enabling the per-16K R/W fields (0x0F/0x10) leaves the region reading open-bus 0xFF. Clearing
> 0x03 bit4 first (reclaiming the 384 KB as shadow, the QEMM/386MAX trade-off) makes D0000/C800 genuine
> R/W RAM (w55→55, wAA→AA). Confirmed against 86Box `scamp.c` `shadow_recalc` (line 764: `RAMMAP_REMP384`
> gates the whole recalc). **`ck_shadow.c` `c12/c13_shadow_set` now clear REMP384 on every RW/RO enable**
> (idempotent; verify-gated). Encoding otherwise confirmed: regs 0x0F(CAXS)/0x10(DAXS), 2-bit fields,
> value 3 = read-int|write-int = R/W.
>
> **Driver-stack e2e (umafill.exe, same machine): 6/6 in-window C/D blocks (C800-DC00, 96 KB) became
> genuine R/W UMBs** through the real ck286-detect → umamap → mm_claim_umb → c12_shadow_set → verify path.
> E000-EC00 candidates correctly `claim FAILED` (our SCAMP window is C/D only; no corruption).

- **CPU**: 286 / 386SX.
- **Handler**: 0x2506–0x277c.
- **I/O port(s)**: **0xEC (index) / 0xED (data)** — the VLSI SCAMP config port, NOT the
  0x22/0x23 C&T pair. CONFIRMED via the shared helpers:
  - read  @0x24db: `out 0xec,idx; in al,0xed`.
  - write @0x24ca: `out 0xec,idx; out 0xed,val`.
  Plus two global-WP toggle stubs @0x24ea (`out 0xfb`) and @0x24f8 (`out 0xf9`), each
  gated by `test byte [0x24bf],0x80` (see reg 0x14 below).
- **Detection/signature**: read reg **0x00**, `and al,0xf8`, require `== 0xD0`
  (@0x2506–0x250f); mismatch → `jmp 0x10e5` abort. CONFIRMED. Reg 0x00 low 3 bits =
  revision (ignored here).
- **Config/WP-mode register 0x14**: read into [0x24bf] @0x2511; **bit7** selects the
  write-protect mechanism. If set, the handler SMC-patches its unload stub
  `mov word [0x2739],0x9090` (@0x251d) to NOP the `out 0xfb` teardown, i.e. bit7 picks
  between the port-0xFB global-WP path and the in-register WP path. CONFIRMED.
- **Global control register 0x03**: read into [0x24c0]/[0x2759] @0x2523; carried as `dl`
  through the map loops. `and dl,0xef` (clear **bit4**) marks "remap being torn down"
  when any shadow is enabled (@0x259f/0x25bc/0x25db). Re-written around every shadow
  update (@0x25fa `and al,0xef`, restored @0x2631). CONFIRMED.
- **Shadow-enable registers 0x0E, 0x0F, 0x10, 0x11**: four bytes read @0x252e–0x254b into
  [0x24c2/c4/c6/c8]; 32 bits processed **2 bits/segment** (`shr bx / rcr ax` ×2, 16-iter
  loop @0x2564). Per DOC the granularity is **mixed**: 32K for A0000–BFFFF, **16K for
  C0000–DFFFF**, 32K for E0000–FFFFF. The driver builds the three regions separately —
  A/B from [0x17e] (4-iter, `test bl,3`, @0x2598), C/D from [0x17f] (8-iter ×16K,
  @0x25b6), E/F from [0x180] (4-iter, @0x25d4) — then writes them back @0x2601–0x2631
  (arm) and re-reads/updates @0x2697–0x26bc. CONFIRMED.
- **ROM-enable / Write-protect**: no separate ROM-enable index. WP is applied globally by
  the `out 0xfb` (arm, @0x24ea before each write burst) / `out 0xf9` (release, @0x24f8
  after) toggles when reg 0x14 bit7 is clear; otherwise via the register path. Per DOC:
  C0000–DFFFF shadowed ROM always protected; a 32K E0000–FFFFF segment is protected only
  if entirely ROM, and is marked **read/write** if it shares the 32K with a UMB. Segment
  size for protect: 32K in E/F, 16K in C/D. CONFIRMED (helpers), INFERRED (exact
  polarity of 0xFB vs 0xF9).
- **DRAM / memory-config / relocation**: can remap **A0000–FFFFF** to top-of-extended
  only when installed RAM is **exactly 1/2/3/4 MB**; enabling any shadow removes the
  remap and shrinks extended memory. Handler gates on `INT 15h AH=88h` @0x2718 with
  `cmp ax,0x0d80; ja …` and compares saved reg 0x03 [0x24c0] vs current [0x24c1] @0x2721
  to book the ext-mem loss into [0x0112]=0xfe80 (−384K) @0x272a. CONFIRMED.
- **EMS handling**: none in this handler (no 0xE8/0xEA frame programming — that appears
  only in /C=13). "Remap" is the A0000–FFFFF→top backfill described above.
- **Notes / quirks**:
  - Unload/restore pointer parked in [0x0172]=0x2737. Far stub @0x2739: `out 0xfb` (unless
    NOP-patched), then restore regs 0x0E,0x0F,0x10,0x11 and 0x03 from saved copies via the
    0x275e (out 0xec/0xed) stub; retf. CONFIRMED.
  - A0000–BFFFF *is* usable here (unlike /C=11), at 32K granularity.
- **vs our ck286 model**: fully divergent — different transport (0xEC/0xED), a signature
  register (0x00 & 0xF8 == 0xD0), packed 2-bit/segment shadow bitmaps (0x0E–0x11), a
  WP-mode select bit (reg 0x14 bit7) and out-of-band global WP toggles (0xFB/0xF9). No
  correspondence to SCAT's 0x48/0x49/0x4B/0x4C. New descriptor required.
- **Confidence**: CONFIRMED for ports, signature, and all register indices (offset-cited);
  INFERRED for the precise 0xFB/0xF9 arm-vs-release polarity and the E/F 32K WP nuance
  (taken from DOC).
