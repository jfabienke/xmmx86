---
name: xmm286-umbpci-re
description: "Complete RE of UMBPCI.SYS — PCI-chipset shadow-RAM UMBs, the next lift target after the ISA /C= families"
metadata: 
  node_type: memory
  type: project
  originSessionId: 9d876f7f-8849-4376-9a0a-5f6fc500300a
---

**LIFTED 2026-07-06 (commit ece1b0f): all 24 PCI-chipset shadow-UMB families + the 284-chipset detection
table are implemented** in `rampage-jit/ck_pci.c` (+ generated `ck_pci_data.h` via `tools/mkpcidata.py`,
which extracts the register facts from the gitignored reference binary into our structs). PCI BIOS INT
1Ah transport (16-bit byte calls, plain `int86`; host build has a PCI config-space sim). Apply = the
exact +0x4A02 RMW `new=(old&~and)|(or&and)`, dev_flag routes host-bridge vs companion (PIIX) writes.
`pci_probe()` returns `ops_pci`, wired LAST into `ck286_table[]` under the `PCI=1` build knob → the
existing verify-gated `chipset_umb_provision → uma_find` pipeline consumes it unchanged (uma_find
write/read-back is the universal backstop). `test_pci.c` = **24/24 host goldens** (Intel PAM/i810/VIA/ALi
exact register writes, reject, disambiguation, full provision integration); full suite green.
**Byte-identical lean resident preserved (21400 / `1db1a8fad48b3c9f` via NOCHIP=1)**; default CHIP blob
unchanged (guard-verified); PCI=1 = +10 KB in the INIT-reclaimed CHIP blob (0 resident bytes). `flag8`
MTRR-WB deferred. **SILICON-PROVEN on 86Box (commit 602a2e6): `rampage-jit/pciwr.c` (links real
ck_pci.c) on an emulated Intel 430VX Pentium → host bridge 8086:7030 (82437VX, the exact ID in our
table), probe matched via table + PIIX3 0x7000 disambig → PAM descriptor 2, `4/4 D-segment regions
became R/W UMBs` (D000-DC00 genuine R/W DRAM).** Like SCAMP, the PCI PAM path is now proven e2e on
modelled silicon. **Harness gotchas (profile `/tmp/xmm286pcivx`):** the Intel **Endeavor** i430FX PnP
BIOS HANGS headless at a Press-F1/ESCD prompt (F000:3C6D spin) — use an **Award** board (86Box machine
`430vx`, ROM 55XWUQ0E.BIN from 86Box/roms); `gfxcard=et4000ax` (NOT `cl_gd5428` — invalid id → no video
→ BIOS hang); DON'T clobber the FreeDOS `SHELL=\FREEDOS\BIN\COMMAND.COM …` line in FDCONFIG.SYS; end
FDAUTO.BAT with `FDAPM POWEROFF` for a clean capture; 86Box rewrites 86box.cfg on exit (set gfxcard
before each run). 86Box `430vx` presents real Intel IDs (PIIX3 IDE 8086:7010 in the Award PCI listing).

**UMBPCI.SYS fully reverse-engineered (2026-07-06, commit 1269d58).** It's the PCI-era analogue of our
`ck_shadow.c` ISA chipset-UMB engine: a real-mode driver (c't/Uwe Sieber V3.90, 20108 B, sha256
`c3ca4c45`) that makes UMBs from PCI-chipset shadow RAM with no EMM386. Record in
`docs/re/umbpci/umbpci-red.md` + full 284-row table in `umbpci-chipset-table.md`; binary gitignored under
`artifacts/umbpci/`. Interop RE (EU SW Directive Art. 5-6).

Architecture (all decoded end-to-end, offset-cited):
- **Transport = PCI BIOS INT 1Ah** (B101 present, B108/B10B read/write config byte, B102 find-device) —
  NOT hardcoded 0xCF8. A NEW transport class for us (like TACT's word bus was).
- **Detection** = 284-record table @0x0EFC (u16 vendor, device, disambiguation-device, descriptor-ptr,
  flag8, flag10, 21B name). 220 supported (Intel 135 / VIA 39 / SiS 33 / ALi 12 / Transmeta 1) + 64 point
  at 0x3460 = the `00 00` empty terminator (shadow nothing). Disambiguation = a 2nd PCI device (PIIX/
  PIIX3/PIIX4) checked to split chipsets sharing a host-bridge device ID.
- **Shadow** = 25 table-driven descriptors; apply routine @0x4A02. Op = `[reg_lo][dev_flag][and_mask]
  [or_mask]`, RMW `new=(old&~and)|(or&and)` (or==and SET, or==0 CLEAR); dev_flag=1 routes to the companion
  device (`cs:0xA0`), else host bridge (`cs:0x9E`). **Intel = PAM nibbles** (bit0/4=RE, bit1/5=WE per 16K),
  window relocated by generation: 430/440 = **0x59-0x5F**, 845-965/Core = 0x90-0x96, Core 2-8th = 0x80-0x86,
  Nehalem = 0x40-0x46; i810 = packed 0x51 (64K gran); Poulsbo = clear bit0 of 0xD8. **430/440 E0000-EFFFF
  also needs PIIX 0x69 b3 set + 0x4E(XBCS) b6 clear** on the companion. VIA = 0x61/0x62/0x63 (+0x4E/0x4F/
  0x52 aux); SiS = 0x70-0x76 (+0x48/0x49); ALi = 0x4C-0x51 / 0x84-0x93.
- **flag8 = MTRR write-back cacheability gate** (≠0 → mark UMBs WB via fixed MTRRs 0x268-0x26F, 2nd table
  @0x48EE) — NOT a register-layout selector. **flag10 = disposition code 0-6** (0 ok / 1 untested-prompt /
  2-6 refuse-with-message).
- **Resident = just 149 bytes**: an XMS Fn10h "Request UMB" hook patched into HIMEM's jmp-chain tail;
  blocks published via DOS=UMB. Everything else is INIT, reclaimed. No INT 2Fh handler.

**Why it's the top lift target:** extends chipset-UMB coverage from 286/386 ISA (all /C=02-18 done, see
[[xmm286-umbdrvr-catalog]] / [[xmm286-chipset-umb]]) to the ENTIRE PCI era. Descriptor shape maps directly
onto `ck_shadow.c` (region→(reg,mask) + write/read-back VERIFY backstop). **The Intel 430/440 PAM path is
86Box-VALIDATABLE** (i430FX/HX/VX, i440BX are modeled) — so unlike /C=16 TACT (no emulator anywhere) it
could be proven e2e on emulated silicon like SCAMP was. Phased lift plan in the record's final section:
(1) PCI-BIOS transport, (2) host-bridge detect + disambiguation, (3) Intel PAM 0x3616 first, (4) other
families cheap once transport exists. NOT yet implemented — RE only.
