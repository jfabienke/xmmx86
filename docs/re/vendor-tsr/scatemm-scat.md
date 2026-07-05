# SCATEMM.SYS — C&T 82C235 SCAT / 82C836 SCATsx shadow-RAM register model
_RE'd 2026-07-05 14:08 CEST · interop RE under EU SW Directive Art. 5–6 · binary gitignored (artifacts/vendor-tsr/scat/…/SCATEMM.SYS), findings tracked_

**Binary:** `SCATEMM.SYS` — Chips & Technologies 82C235 (SCAT) / 82C836 (SCATsx) vendor EMS driver,
DOS device `EMMXXXX0`, ©C&T 1989-91, 29118 B (1991-01-08), MZ (load module @ file 0x200; but r2/ndisasm
file offsets are 1:1 with the loaded image — verified `px @0x64a3` == ndisasm `0x64a3`).

## Config-register access — CONFIRMED, no unlock gesture
Indirect index/data via **port 0x22 (index) / 0x23 (data)**. Two helper thunks (index in `AH`):
- **write** `0x6489`: `xchg al,ah / out 0x22,al / xchg al,ah / out 0x23,al / ret`
- **read**  `0x6496`: `xchg al,ah / out 0x22,al / xchg al,ah / in al,0x23 / ret`

**There is NO unlock/knock** before 0x22/0x23 writes — access is direct. (The routine at `0x6464`,
called from `0x6327`, writes `0x05`/`0x0A` to a reg and reads them back — that is the *chip-presence*
probe behind "Cannot detect mapping hardware", not an unlock.)

## Register map — CONFIRMED from the index table @ 0x6331
`mov al,0x48 / call 0x64a3` fills 12 incrementing bytes (0x48..0x53) into `cs:0x1320`:

| index | register | notes |
|---|---|---|
| **0x40** | version/ID | `0x6336`: `and al,0x0F` → `cs:0x62a2`; `cmp ≥3` ⇒ SCATsx (wider decode) |
| **0x48** | ROM enable | per-32K ROMCS, C0000-FFFFF (only *read* by the driver, `test al,0xC0` @0x6C70) |
| **0x49** | RAM write-protect | per-32K; **NEVER written by SCATEMM** (left as BIOS SETUP set it) |
| **0x4A** | shadow-enable 1 | A0000-BFFFF (video) — excluded from UMB use |
| **0x4B** | shadow-enable 2 | C0000-DFFFF, per-16K |
| **0x4C** | shadow-enable 3 | E0000-FFFFF, per-16K |
| **0x4D** | DRAM config | low nibble = mem-size code; the shadow gate |
| **0x4E** | **EXTENDED BOUNDARY** | top-of-DRAM / relocation split — **only READ**, never written |
| **0x4F** | EMS control | bit0=I/O 0x208-vs-0x218, bit6=driver EMS-enable, bit7=SETUP EMS-enabled (fatal if clear) |

## EXTENDED_BOUNDARY (0x4E) — CONFIRMED index, READ-ONLY in this driver
The driver reads 0x4E, masks the low nibble, and decodes it to a top-of-DRAM in **64K units**:
```
636A  mov al,[cs:0x1326]  ; 0x4E      63F5  (SCATsx twin)
636E  out 0x22,al                     decode table 0x6313
6372  in  al,0x23
6377  and al,0x0F         ; boundary code 0..15
637B  mov bx,0x6303       ; SCAT decode table
6380  mov al,[cs:bx+si]   ; -> 64K units
6385  mov [cs:0x132e],ax
```
Decode tables (low nibble → 64K units):
- SCAT `0x6303`: `00 10 14 18 20 30 40 60 80 A0 C0 E0 00 00 00 00` (code 6→0x40=4MB, 0x0B→0xE0=14MB)
- SCATsx `0x6313`: `00 10 14 18 20 30 40 50 70 80 90 A0 B0 C0 D0 F0` (finer)

**So the DRAM relocation that puts writable DRAM behind — or steals it from — C0000-FFFFF is set by
BIOS SETUP, and SCATEMM only consumes the boundary.** That is the piece a runtime UMB provider must
write itself (QEMM/386MAX technique); the vendor EMS driver never does.

## Shadow-enable sequence the driver issues — CONFIRMED
RMW-OR the three shadow-enable regs with masks from the runtime array `cs:0x60e6` (+5/+6/+7),
populated during the frame/EXCLUDE/INCLUDE scan:
```
691F  reg 0x4A  (RMW-OR [si+5])      693D  reg 0x4B  (RMW-OR [si+6])      695B  reg 0x4C  (RMW-OR [si+7])
```
EMS-control 0x4F (`0x64CD`–`0x652B`): bit0 I/O-select, bit6 driver-enable, bit7 tested (SETUP gate).
**Reg 0x49 (write-protect) is never touched** — SCATEMM's shadow is for read-mapping ROM images into
its EMS bookkeeping, not for producing writable UMBs.

## Memory-size gate — reg 0x4D low nibble; NO INT 15h
`CD 15` grep is empty. Gate: `0x69A3` reads 0x4D, `and al,0x0F` (SCAT) / `0x1F` (SCATsx), `cmp al,3`;
decoded via tables `0x62a3`/`0x62c3`/`0x62cf` and cross-checked against the 0x4E boundary @`0x698D`.

## Bottom line for XMMx86 / issue #126 (SCAT read/WRITE UMBs) — RESOLVED, 0x4E NOT needed
Our `ck286.c scat_shadow_set` already matches the correct hardware semantics for RW: it clears ROM
(0x48), **clears WP (0x49)**, and sets shadow-enable (0x4B/0x4C), gated on 0x4D low-nibble≥4 — CONFIRMED
correct here (0x4A is video, rightly excluded).

**86Box test (2026-07-05, `scatwr.exe` on `deskmaster286` @4MB, profile /tmp/xmm286dm) SETTLES it:**
```
SCAT ver=01 rom48=C0 wp49=00 shen4B=00 dram4D=06(nib=6) ext4E=00
D000 rd0=00 w55->55 wAA->AA => WRITABLE-RW-UMB      (0x4E left at 00 throughout)
```
Enabling shadow (0x4B bit4 = D0000) with DRAM nibble ≥4 makes the block **read/WRITE** — writes stick,
read-back matches. **0x4E is irrelevant to C0000-DFFFF writability.** My earlier hypothesis (that 0x4E
relocation was the #126 blocker) was WRONG; it over-generalized a prior test that drove the *NEAT*
registers (0x65-0x69) on a SCAT box. This re-confirms the 2026-07-04 finding (commit 50d4559): SCAT R/W
UMBs work on 86Box with our existing register logic; no QEMM-style 0x4E write is required.

Refinement vs the 2026-07-04 note ("scat.c never consults 0x49"): current 86Box `scat.c` **does** check
WP reg 0x49 in the mem-write handler — `if (regs[0x49] & (1<<((addr-0xC0000)>>15))) return;` (per-32K, bit
SET = write blocked). So clearing 0x49 for RW (which `scat_shadow_set` does) **is** necessary; in this
test 0x49 happened to already be 00. The 0x4E decode tables above remain valid RE of the SCATEMM binary
but are not on the UMB-writability path.
