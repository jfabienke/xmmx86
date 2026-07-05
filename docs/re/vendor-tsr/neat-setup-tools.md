# SETNEAT3.COM / QUICKSET.EXE — C&T CS8221 NEAT extended-CMOS config model
_RE'd 2026-07-05 14:08 CEST · interop RE under EU SW Directive Art. 5–6 · binaries gitignored (artifacts/vendor-tsr/neat/…), findings tracked_

**Binaries:** `SETNEAT3.COM` (©Chips & Technologies, .COM @ CS:0x100) and `QUICKSET.EXE` (MSC, MZ) —
the NEAT (CS8221) extended-CMOS configuration/quick-setup tools shipped with NEATEMM/EMM.

## Headline: there is NO config-register unlock gesture
The "hidden gesture" a generic 0x22/0x23 driver misses is **not a port unlock** — it is the
**extended-CMOS provisioning contract**. Neither tool programs the live chipset (0x22/0x23) config
path; both write an **extended-CMOS image** and rely on a **hard reboot** so the BIOS copies CMOS →
NEAT chipset registers at POST. So for a *runtime* driver like XMMx86, the live 0x22/0x23 access we
already use needs no unlock — CONFIRMED. The setup-tool mechanism (persist + reboot) is a BIOS-SETUP
replacement, out of scope for a resident UMB provider (no code change; it validates our approach).

## Access mechanism — CONFIRMED: standard CMOS 0x70/0x71, extended indices 0x40–0x7F
82C206 RTC extended RAM (indices ≥0x40), no bank-select/magic. `SETNEAT3` primitives (index `AH`, val `AL`):
```
read  2537:  xchg ah,al / mov dx,0x70 / out dx,al / xchg ah,al / mov dx,0x71 / in al,dx / ret
write 2546:  xchg ah,al / mov dx,0x70 / out dx,al / xchg ah,al / mov dx,0x71 / out dx,al / ret
```
Callers pass 0x40–0x7F directly (bit7 clear). The only `out 0x70,0x80` is the reboot path's NMI-disable,
not a chipset unlock. No INT 15h, no dedicated C&T port. `QUICKSET.EXE` uses the same 0x70/0x71 pair
(index/data in globals `[0x3606]`/`[0x3607]`); menu "5. WRITE TO CMOS AND REBOOT." confirms the model.

## Config layout / checksum / validity — CONFIRMED from SETNEAT3 init/validate (sub @0x1C27)
- **CMOS 0x40 = config-valid flag** (`test al,0x80`; written last as `0x80` @0x1C90).
- **CMOS 0x41–0x53 = the 19-byte NEAT extended-register image.**
- **CMOS 0x7E/0x7F = 16-bit checksum** = plain sum of CMOS[0x41..0x53] (sub_2308; hi→0x7E, lo→0x7F).
- **Validate:** 0x40 bit7 set AND stored checksum matches → skip re-init; else zero 0x40–0x7F, write
  defaults, recompute, set flag.
- **Default table @0xAF5** (16 idx,val pairs): `41=C0 44=00 45=46 46=2C 48=00 49=0E 4A=00 4B=00 4C=00
  4D=00 4E=80 4F=A3 50=1F 51=20 52=00 53=02`.

## #*.CFG / .SHW / .EXT / .EMS ground-truth images — CONFIRMED mapping
134-byte file = 6-byte header (`AA55` + `"1.00"`) + 128 CMOS bytes 0x00–0x7F. **file offset = CMOS
index + 6** (verified: default 0x45=0x46 at file 0x4B, 0x53=0x02 at file 0x59). Non-zero registers +
the `.SHW`/`.EMS` deltas decode reg **0x4F** (baseline 0xC3):
- `.EMS` 0xD3 = baseline **+ bit4 (0x10)** ⇒ **bit4 = EMS enable**
- `.SHW` 0x83 = baseline **− bit6 (0x40)** ⇒ **bit6 = shadow control, active-low (0 = shadow on)**
- 0x49 bit7 set when >1MB; 0x50 upper nibble = EMS size; 0x53 = expanded-mem quantity (02→26→86).
(0x49/0x4F/0x50/0x53 bit *meanings* INFERRED from the CFG-image diffs; access mechanism, layout,
checksum, valid flag, and file↔CMOS +6 offset are CONFIRMED from disassembly.)

## Apply = hard reboot
After writing image+checksum+flag: `cli; out 0x70,0x80; out 0x21,0; out 0xA1,0; out 22h/23h (idx 09=01,
0D/0E/0F=FF to quiesce EMS); jmp far [0xBA7]` where `[0xBA7]=F000:FFF0` (CPU reset). BIOS then loads
CMOS 0x40–0x53 into the NEAT chipset. Matches EMM.DOC ("run SETUP and enable EMS") and QUICKSET's menu.

## Bottom line for XMMx86
No unlock gesture to adopt; our runtime 0x22/0x23 NEAT access is already correct. The reusable insight
is the **NEAT extended-CMOS provisioning contract** (image 0x41–0x53 + checksum 0x7E/0x7F + valid flag
0x40 bit7) — relevant only if we ever want to persist config across a cold boot (a BIOS-SETUP-style
feature), not for live UMB provisioning. The 134-byte `#*.CFG` files are literal snapshots of it.
