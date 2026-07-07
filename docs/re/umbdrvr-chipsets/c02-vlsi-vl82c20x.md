# /C=02  VLSI VL82C201 / VL82C202 / VL82C203 / VL82C204 (all 4 chips required)
_Last updated: 2026-07-05 09:40 (local)_

> **LIFTED 2026-07-05 (host-golden), then DATASHEET-CONFIRMED + polarity-fixed.**
> `ops_vlsi_vl82c20x` in `ck_shadow.c` (bespoke port-0x9F 8×-arm transport
> `vl20x_read16/write16`; AH=RER/enable, AL=WPR/write-protect per 64K; C/D window on
> segs bit2/bit3), wired into `ck286_detect`, host-sim'd via cksim port 0x9F.
>
> **1990 VTI Computer Products Databook, VL82C202 pp.4-118..4-120 (Tables 1&2)**
> CONFIRMS: port 0x9F, 64K granularity, bit order b0=A0000..b5=F0000, and the unlock
> (8 writes — data don't-care; 9th write = RER read-enable, 10th = WPR write-protect;
> counter clears on any IOR / IOW-to-other-addr / reset / 10th write). **CORRECTED vs
> the initial lift: WPR polarity is bit SET = write-PROTECTED, CLEAR = writeable** —
> the first commit (7fc324a) had it inverted (would have write-protected every RW UMB,
> the SCAMP failure class). Fixed 2026-07-05. Byte order in our explicit-byte helper
> (AH first→RER, AL second→WPR) is correct; the "one 16-bit reg" is really two 8-bit
> regs (RER then WPR). 12 goldens (116/116); default .SYS byte-identical (CHIP-only).
> No emulator models VL82C20x (86Box/MAME/PCem all model the later 0xEC/0xED SCAMP
> generation, architecturally different). Soft real-world witness: VOGONS t=81482
> (UMB_DRVR + VL82C202 → ~170 KB UMBs).
>
> **TRIPLE-CONFIRMED by VLSI's own VEMM.ASM source (©1989, artifacts/vendor-tsr/vlsi/):**
> the WPR polarity fix is vindicated — `TEST AL,WPMASK / JZ usable` means bit SET =
> write-PROTECTED. Also: unlock = 8 don't-care accesses then access 9 = RER, access 10
> = WPR (comment "(8+1 TIMES)"); RER SET = read-ENABLED; per-64K bit0=A0000..bit4=E0000
> (VEMM uses bits 0-4 only; F=BIOS). VEMM uses UNIFORM accesses (all IN to read / all
> OUT to write) — our transport now matches that real-hardware-safe pattern.

- **CPU**: 286 / 386SX (DOC line 619)
- **Handler**: 0x13E0–0x14DA (helpers 0x13A8 write, 0x13C4 read; phase-2 fragment at 0x14C8)
- **I/O port(s)**: **single port 0x9F**, with a VLSI-specific "**write-the-byte-8-times**" confidence gate. This is NOT the C&T 0x22/0x23 index/data pattern.
  - **Read helper 0x13C4**: `out 0x9F,al` ×8 with `al=0x00` (cx=8 loop, 0x13C9–0x13CF), then `in al,0x9F` twice (0x13D1, 0x13D9) → returns the 16-bit config as `AH`=first byte, `AL`=second byte.
  - **Write helper 0x13A8**: `out 0x9F,al` ×8 (cx=8 loop, 0x13AB) — the repeated byte arms/selects — then `out 0x9F,AH` (0x13B5) and `out 0x9F,AL` (0x13BD) write the 16-bit value. So a write takes `AX`: high byte `AH` written first, low byte `AL` second, mirroring the read order.
  - Net model: one 16-bit shadow-control register reached through port 0x9F, guarded by the 8× repeated-write mechanism.
- **Detection/signature** (0x13E0–0x13F5, CONFIRMED): read config via 0x13C4, then require all of:
  1. `cmp ah,al` — both bytes equal (0x13E3).
  2. `test ax,0x0303 == 0` — bits 1,0 of each byte clear (0x13EA).
  3. `(ax ^ 0xC0C0) & 0xC0C0 == 0` i.e. `ax & 0xC0C0 == 0xC0C0` — bits 7,6 of each byte set (0x13EF–0x13F5).
  Any failure → `jmp 0x10E5` (abort). Original config saved: `AL→[0x13A7]`, `AH→[0x13A5]` (0x13F7/0x13FA).
- **Shadow-enable**: **per-64K granularity** (DOC: "maps and protects in 64k segments"). The enable byte is `AH` of the 16-bit register. Mask built at 0x1416–0x143C: from the requested-region bitmap `[0x17E]/[0x17F]/[0x180]`, one bit per 64K segment (`dh` starts 0x01, rotated left each of 6 outer iterations; inner loop shifts the request mask right by 4×16K=64K per step). Result `dl` → `[0x13A6]` = per-64K enable, bit0=A0000-AFFFF … bit5=F0000-FFFFF (6 segments A0000–FFFFF).
- **ROM-enable / copy sequence** (INFERRED flow, CONFIRMED writes):
  - Transient write `AX=0x3C00` (0x1447, `call 0x13A8`) → 16-bit value 0x3C00: enable byte 0x3C = segments C,D,E,F (bits 2-5) shadow-on, protect byte 0x00 = all protected; immediately followed by restore of the saved original `[0x13A7]/[0x13A5]` (0x1450). Purpose is a brief known-state toggle around `call 0xDEF`; exact intent unconfirmed.
  - Main ROM-copy/install is `call 0xFD2` (0x145B, shared routine).
- **Write-protect / RW**: **per-64K**, low byte `AL` of the 16-bit register (0=protected/read-only, 1=read/write). Built at 0x145E–0x1485: start from the enable mask `[0x13A6]`, and with `dh=0xFE` (rotated) clear the protect bit of every 64K segment that contains a requested UMB → those 64K become R/W. Final config write at 0x1487–0x148E: `AL=dl` (WP/RW mask), `AH=[0x13A6]` (enable mask), `call 0x13A8`. DOC: "64k segments containing UMBs are set to read/write; if the 64k segment also contains a rom shadow, it is not protected."
- **DRAM / memory-config**: **none** — no `int 15h`, no relocation anywhere in 0x13E0–0x14DA. The VL82C20x does not steal/relocate the A0000–FFFFF motherboard RAM, so extended-memory size is unaffected (contrast /C=01 and /C=03).
- **EMS handling**: none in this handler.
- **Notes / quirks**:
  - **Hardware prereq (DOC line 622)**: a jumper or switch must enable the chipset's shadow-RAM ability; the driver cannot set that. If wrong, /C=02 silently fails to shadow.
  - Coarse 64K enable *and* 64K protect means you cannot protect a ROM and R/W-enable a UMB in the same 64K — DOC advises excluding the non-ROM half of the 64K to keep a ROM protected.
  - Final RAM verify loop at 0x1491–0x14B0 (`bx=0xA000`, `cx=0x16`=22×16K, `call 0x1036`); on failure restores original config (0x14BA) and errors out (`jmp 0x1094`). On success installs phase-2 pointer `[0x172]=0x14C8`.
- **vs our ck286 model**: does **not** fit the C&T 0x22/0x23 index/data model at all. Key differences: (1) single port 0x9F, not an index/data pair; (2) a repeated-8×-write confidence gate instead of index-then-data; (3) one 16-bit register carrying both enable (high byte) and write-protect (low byte), both at 64K granularity, rather than separate ROM/WP/shadow-enable index registers; (4) no DRAM-relocation/EXTENDED_BOUNDARY concept.
- **Confidence**: CONFIRMED for port, signature, 8×-write mechanism, enable byte (AH, per-64K) and WP byte (AL, per-64K), all offset-cited. INFERRED for the exact purpose of the 0x3C00 transient toggle.
