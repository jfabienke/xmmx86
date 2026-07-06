# UMBPCI.SYS — reverse-engineering record

_RE 2026-07-06 (local) of UMBPCI.SYS V3.90. Authorized interoperability RE of hardware-register facts
(EU SW Directive Art. 5–6); the binary stays gitignored under `artifacts/umbpci/`, this factual record
is the tracked artifact. Full chipset dispatch table extracted in `umbpci-chipset-table.md`._

## What it is

**UMBPCI.SYS** creates DOS **Upper Memory Blocks (UMBs) from PCI-chipset shadow RAM** in **real mode,
without EMM386/paging** — the same technique as our `ck_shadow.c` ISA chipset-UMB engine, but for the
**PCI era** (Intel 430/440 through Core i7, VIA, SiS, ALi). It enables the chipset's shadow-RAM
attribute bits for the C0000–EFFFF region so the DRAM under those ROM/hole addresses becomes readable +
writable, then publishes those blocks to DOS as UMBs.

- **Provenance**: `artifacts/umbpci/e/UMBPCI.SYS`, 20,108 B, sha256 `c3ca4c45e1dbc2b413f9a4879b698067d49a6dc9c700a5e124ddc7767699d006`.
- Banner: `UMBPCI c't 11/95 - Siering/Schäpers/Stiller` / `V3.90 - support for new chipsets and CPUs -
  Uwe Sieber 04/1996-09/2021`. Freeware, actively maintained to 2021 (`mail@uwe-sieber.de`).
- DOS **character** device driver, name `UMBPCIXX`. 16-bit real mode; loads at CS:0000 = file offset 0.
- Usage: `DEVICE=UMBPCI.SYS [/I=aaaa-bbbb ...]`; no params = use all free ranges. Range C800–EFFF,
  16 KB blocks (4 KB on AMD K7/K8). Requires a loaded XMS driver (HIMEM).

## Architecture (three parts)

### 1. Transport — PCI BIOS, INT 1Ah / AH=B1h (NOT hardcoded 0xCF8)

UMBPCI never touches config ports `0xCF8/0xCFC` directly (0 occurrences). All PCI config access goes
through the **PCI BIOS** real-mode services on **INT 1Ah**, function `AH=0xB1`:

| AX | Service | Regs |
|----|---------|------|
| `B101` | PCI BIOS present | returns `EDX='PCI '`, AH=0 if present (checked @0xDFE, 0xE07 `cmp dx,'CP'`) |
| `B108` | read config **byte** | BX=(bus<<8)\|(dev<<3)\|func, DI=reg → CL |
| `B109` | read config **word** | … → CX (e.g. @0xE25: `mov ax,B109; int 1Ah`) |
| `B10A` | read config **dword** | … → ECX |
| `B10B/C/D` | write config byte/word/dword | value in CL/CX/ECX |

This is why the earlier `0xCF8` opcode scan found nothing — the mechanism is delegated to the BIOS,
making UMBPCI portable across PCI config mechanism #1/#2. **For an XMMx86 lift this is a NEW transport
class** (PCI-BIOS INT 1Ah) distinct from every port-based ISA class we have.

### 2. Detection — a 284-entry chipset dispatch table @ 0x0EFC

284 fixed **33-byte records** (file 0x0EFC–0x3398, 9,372 B). Record layout:

| off | size | field |
|-----|------|-------|
| +0 | u16 | host-bridge **PCI vendor ID** |
| +2 | u16 | host-bridge **PCI device ID** |
| +4 | u16 | **disambiguation device ID** — a *second* PCI device (usually the ISA/south bridge) checked when several chipsets share a host-bridge device ID. E.g. Mercury/Neptune `04A3` and 430VX `7030` each appear 2–3× disambiguated by PIIX `122E` / PIIX3 `7000` / PIIX4 `7110`; `0` = none |
| +6 | u16 | **near pointer to the shadow DESCRIPTOR** (see §3) |
| +8 | u8 | **flag8 — MTRR write-back cacheability gate** (§7): `≠0` = "CPU has P6 MTRRs, mark the new UMBs Write-Back cacheable" (a *separate* MSR pass); it does NOT select the register layout (the descriptor pointer does). Tracks CPU generation |
| +9 | u8 | 0 |
| +10 | u8 | **flag10 — disposition/message code 0–6** (§7): 0=supported, 1=supported-but-untested (prompts), 2–6=refuse with a specific reason. NOT a descriptor selector |
| +11 | u8 | 0 |
| +12 | 21 | name string (`$`-terminated, space-padded) |

**Coverage: 284 chipsets → 220 with a real shadow descriptor + 64 pointing at the empty terminator.**
Supported by vendor: **Intel 135, VIA 39, SiS 33, ALi 12, Transmeta 1**. The 64 "reject" entries (ATI,
nVidia, UMC, IBM, ServerWorks, Compaq, OPTi, Cyrix, VLSI, PicoPower, modern Intel Xeon/Pentium-N…) point
their descriptor at **0x3460 = the `00 00` end-of-table terminator** (shadow nothing), and are recognized
purely so `flag10` (2–6) can print a precise reason ("no shadow RAM", "config mechanism unsupported",
"doesn't work as documented"…) instead of "unknown chipset". Full table in `umbpci-chipset-table.md`.

Detection flow: PCI BIOS present → read host bridge at bus0/dev0/func0 vendor+device → linear-search
the table → if a record has a disambiguation ID, verify that second device is present → dispatch to the
record's descriptor. (Detailed disasm: §4.)

### 3. Shadow programming — 25 table-driven DESCRIPTORS

The record's descriptor pointer (+6) selects one of **25 distinct descriptors** (0x3460–0x4814). A
descriptor is a **DATA table** (not code): a list of variable-length records, one per 16 KB UMA region,
mapping that region to the PCI **config register + bit-mask** that controls its shadow read/write
enable. A single generic apply routine walks the descriptor and does a PCI-BIOS read-modify-write per
region. This is the same descriptor-driven shape as our own `ck_shadow.c` — a clean lift target.

**Descriptor record format** (code-verified from the apply loop @0x4A02):
```
[00] [seg_hi] [reclen] [00]   <op> <op> …   00 00   (op list ends at reg==0)
   where each <op> = [reg_lo] [dev_flag] [and_mask] [or_mask]   (4 bytes)
```
- `seg_hi` = 16 KB region base high byte: C0,C4,C8,CC,D0,D4,D8,DC,E0,E4,E8,EC,F0,F4,F8,FC
- `reclen` = record length (stride to next region record); longer when a region carries extra ops
- each `<op>` programs one 8-bit PCI config register via a **read-modify-write byte**:
  **`new = (old & ~and_mask) | (or_mask & and_mask)`** → `or_mask==and_mask` **sets** the field
  (read+write-enable), `or_mask==0` **clears** it (restore / expose-DRAM attribute)
- **`dev_flag`** (byte 1) selects the target device: `0` = the **host bridge** (`cs:0x9E`), `1` = the
  **companion/disambiguation device** (`cs:0xA0`, e.g. the PIIX ISA bridge). The register offset is
  `reg_lo` alone (8-bit) — this is how the Intel E-segment fixups (`69 01 08 08 / 4E 01 40 00` = set
  PIIX 0x69 bit3, clear PIIX 0x4E bit6) reach the companion function.

**Intel 430/440 archetype (descriptor 0x3616 — PAM):** each region maps to an Intel **PAM register**
(Programmable Attribute Map) at config offset **0x59–0x5F**, low or high nibble, where **bit0=read-enable,
bit1=write-enable** per 16 KB. PAM1(0x5A)=C0000-C7FFF, PAM2(0x5B)=C8000-CFFFF, PAM3(0x5C)=D0000-D7FFF,
PAM4(0x5D)=D8000-DFFFF, PAM5(0x5E)=E0000-E7FFF, PAM6(0x5F)=E8000-EFFFF, PAM0(0x59) high nibble=F0000
(BIOS). Setting a region's nibble to `0x3` (RE+WE) turns that 16 KB into R/W DRAM → a UMB.

The 25 descriptors and their chipset counts:

| descriptor | vendor / family | chipsets |
|---|---|---|
| **0x3460** | **REJECT** — recognized, no shadow (flag10=2) | 64 |
| 0x3504 | Intel Saturn/Mercury (82434LX/NX) | 2 |
| **0x3616** | **Intel 430FX/HX/VX/TX, 440LX/BX/GX — PAM archetype** | 11 |
| 0x36D8 | Intel 430MX/i440MX/815/820/850/… + Transmeta | 37 |
| 0x377A | Intel 845–965 / Core i-series (MCH) | 51 |
| 0x381C | Intel (further MCH family) | 26 |
| 0x38BE / 0x3A02 | Intel (small variants) | 2 / 2 |
| 0x3960 | Intel 810/810E/810-M (i810) | 5 |
| 0x3AA4 | VIA Apollo VP/VP2/VP3/MVP3/MVP4/Pro | 20 |
| 0x3BAE | VIA P4X/PT/VT3133 | 15 |
| 0x3C50 | VIA CX700/VX800/VX855/VX900 | 4 |
| 0x3E04 | SiS 5xx/6xx | 23 |
| 0x3EE6 | SiS 5596/5591/530/540/550 | 5 |
| 0x3FB8/0x408A/0x415C/0x422E/0x4350 | SiS 5581/5571/5511/496/501 | 1 each |
| 0x4422 | ALi Aladdin V (M1541) | 1 |
| 0x44FC | ALi Aladdin II (M1511) | 1 |
| 0x461E | ALi Aladdin III/IV (M1521/M1531) | 2 |
| 0x46F8 | ALi Aladdin Pro II/III/IV + i1 CyberBlade | 4 |
| 0x4772 | ALi Aladdin Pro V (M1651/M1644) | 2 |
| 0x4814 | ALi M1451/M1489 | 2 |

## 4. Resident + INIT control flow

**Device entry points.** STRATEGY @0x00E8 saves the request-header far pointer to `cs:0xE4/0xE6`.
INTERRUPT @0x01B7 (a real device-driver interrupt entry, *not* an INT 2Fh handler) switches to a private
stack, defaults the reply status to `0x8103` (error|done|unknown-cmd), and services **only command 0
(INIT)** — every other device command is rejected. INIT is the routine @0x02F9.

**INIT flow** (`@0x02F9`, pseudocode; all PCI access via INT 1Ah):
```
break_addr = CS:0x0095            ; resident image = 149 bytes (set in prologue)
print banner; scan cmdline for /7 (skip AMD detect), /S (silent)
if PCI-BIOS B101 present-check fails            -> abort "no PCI chipset"
read host-bridge vendor (B109 bus0/dev0/reg0)
if vendor != Intel and not /7 and CPUID says AMD K7/K8:
      AMD-mode: block granularity = 4 KB (cs:0xC0=0x100, shift cs:0xC2=8)   ; else 16 KB
INT 2Fh 4300h XMS present? no -> flag no-XMS ; yes -> 4310h get entry (saved cs:0x80/82),
      probe XMS Fn10h(size=0xFFF): if it returns UMBs -> abort "UMB-server already installed"
parse /I=aaaa-bbbb ranges (@0x0CCE) into the block table at cs:0x12 (up to 6 {seg,size})
      no /I -> auto-scan C000-F000 for free shadowable blocks (@0x04C6)
identify_chipset(@0x4CBE): read host-bridge vendor+device; walk the 0xEFC table:
      for each record: B102 find-device(vendor,device); if disambig-dev(+4)!=0, B102 it too;
      first full match -> store descriptor-ptr(+6)=cs:0x9C, primary BX=cs:0x9E, companion BX=cs:0xA0;
      dispatch on flag10(+10): 0 ok / 1 untested-prompt(ESC aborts) / 2-6 refuse w/ message
for each block: enable_shadow(@0x4A02 or AMD @0x4B60) + zero-fill (16 KB, or 4 KB AMD) with NMI masked;
      RAM write-test the block; if not writable -> abort "No RAM found at segment ..."
if flag8(+8)!=0: mark C0000-EFFFF Write-Back cacheable via fixed MTRRs (@0x4A6F, see §7)
install_resident_xms_hook(@0x0481); return 0x0100 (keep 149 B) or 0x8100 (abort, free all)
```

**The resident provider (149 bytes, CS:0x00-0x94).** UMBPCI shrinks to a tiny XMS hook. At INIT it walks
HIMEM's XMS dispatcher hook-chain to its trailing `jmp short` and rewrites it into `jmp far CS:0x0084`
(chaining the old target via `cs:0x80/0x82`) — inserting itself ahead of HIMEM. The resident trampoline
@0x0084 intercepts **only XMS Fn 10h "Request UMB"**; everything else chains down. The Fn 10h allocator
@0x003E walks the block table at cs:0x12, returns the first block ≥ requested size (AX=1, BX=segment,
DX=size), marks it `0xFFFF` used (**never reclaimed — no Fn 11h handling**), or fails with BL=B0h/B1h.
With `DOS=UMB`, DOS calls Fn 10h at boot and links the shadow blocks into the UMB chain. No-XMS fallback:
stamps a `$UMB…` signature into the first block and activates upper memory standalone. Abort path sets
the INIT break address to 0 so DOS keeps **nothing** resident. **No INT 2Fh handler is installed.**

PCI BIOS calls used: **B101** (present), **B109** (read config word: vendor@0/device@2), **B102** (find
device — table match + disambiguation), **B108/B10B** (read/write config byte — in the apply routine §5).

## 5. The apply routine + Intel descriptor maps

**Apply routine @0x4A02 (code-verified).** Called per UMA region (ES = region segment). It scans the
descriptor (ptr in `cs:0x9C`) for the record whose `seg_hi` matches ES, then walks that record's 4-byte
config-ops. For each op `[reg_lo][dev_flag][and_mask][or_mask]`:
```
bx = dev_flag ? cs:0xA0 (companion device) : cs:0x9E (host bridge)
di = reg_lo                                  ; register offset (8-bit; dev_flag is a SEPARATE byte)
old = B108 read_cfg_byte(bx, di)
new = (old & ~and_mask) | (or_mask & and_mask)   ; or_mask==and_mask -> SET field; or_mask==0 -> CLEAR
B10B write_cfg_byte(bx, di, new)
```
`and_mask` = the bit-field this op owns; `or_mask` = the value forced in. Only the **enable** path ships
(a symmetric "off" would re-run with or_mask=0). A one-time Saturn prep writes `82378.reg0x44=0x17` when
the companion is the 82378 SIO (`cs:0xA2==0x0484`).

**Intel families — same PAM nibble semantics (bit0/bit4 = read-enable, bit1/bit5 = write-enable per
16 KB), PAM window relocated by generation:**

| descriptor | Intel parts | PAM register window | E-segment note |
|---|---|---|---|
| 0x3504 | Saturn, Mercury/Neptune (82424/82434) | host 0x59-0x5F **mirrored** to companion 0x54-0x56 + per-region bit in 0x49 | + 82378 unlock, E-decode fixups |
| **0x3616** | **430FX/HX/VX/TX, 440FX/LX/BX/GX, 450KX/GX** | **PAM0-6 = 0x59-0x5F** (0x0F low / 0xF0 high nibble) | **PAM5/6 not enough** — also (dev1) **set PIIX reg 0x69 bit3 + clear PIIX 0x4E "XBCS" bit6** so the ISA bridge stops decoding E0000-EFFFF |
| 0x36D8 | 430MX/i440MX/440NX/815/820/830/840/850/855 + server 5000/5100/5400/7300 | PAM0-6 = 0x59-0x5F | *no* E-segment fixups (these decode E to DRAM directly) |
| 0x377A | 845/865/875, 915-965, G33/Q35/X38, Core i3/i5/i7 (Nehalem) | **PAM0-6 = 0x90-0x96** (0x03 low / 0x30 high) | — |
| 0x381C | Core 2nd-8th gen, Xeon E3 v3/v4 | **PAM0-6 = 0x80-0x86** | — |
| 0x38BE | Xeon 5600, Core (Nehalem IMC) | **PAM0-6 = 0x40-0x46** | — |
| 0x3960 | i810/810E/810-M | **single reg 0x51**, 64 KB granular (2 bits per 64 KB) | packed |
| 0x3A02 | Poulsbo US15W/X (Atom SCH) | **reg 0xD8: clear bit0** (global "route legacy→DRAM"), no per-16K PAM | inverted polarity |

**Classic 430/440 R/W-UMB recipe:** for each 16 KB block C0000-DFFFF, force the owning PAM register
(0x5A-0x5D) nibble to ones (low `&0F` / high `&F0`) → block becomes read+write DRAM = a UMB. E0000-EFFFF
also needs the two PIIX companion writes above. F0000 (PAM0 0x59 high nibble) is the BIOS shadow, touched
only for completeness. The nibble semantics are constant across every Intel generation; only the register
base moves (0x59→0x90→0x80→0x40; i810/Poulsbo are the exceptions). *[INFERRED: PIIX bit names (0x69 b3,
0x4E/XBCS b6), the 82378 0x44=0x17 prep role, and the register-role names for the 0x80/0xD8 windows.]*

## 6. VIA & SiS descriptor maps

**Refined descriptor format** (confirmed across all VIA/SiS descriptors, 160 records): each descriptor
is 16 fixed region-records `[00][seg_hi][reclen][00] <op>… 00 00`, where each `<op>` is a 4-byte tuple
**`[cfg_reg][aux][mask_lo][mask_hi]`** applied as a PCI-BIOS read-modify-write:
> **`new = (old AND NOT mask_lo) OR mask_hi`** — clear `mask_lo` bits, set `mask_hi` bits.
When `mask_lo==mask_hi` it's a plain "set these bits" (read+write-enable); when they differ, `mask_lo`
is a clear-mask (e.g. VIA 0x52 `80/00` = clear only). `aux` is `01` only for the auxiliary regs (VIA
0x4E/0x4F, SiS 0x48/0x49) — INFERRED = "apply to the secondary/ISA-bridge PCI function", `00` = the
north-bridge shadow register.

### VIA
- **0x3AA4 — Apollo VP/VP2/VP3/MVP3/MVP4/Pro (20):** primary shadow regs **0x61** (C-seg), **0x62**
  (D-seg), **0x63** (E+F), 2 bits per 16 KB = read/write enable. Two extras per record: aux **0x4E/0x4F**
  (`aux=01`, ISA-bridge ROM decode — INFERRED) and **0x52** (clear-only, per-64 KB cacheable/WP release
  — INFERRED). E0000 & F0000 are each a *single 64 KB* shadow unit (reg 0x63 bits7-6 = E, bits5-4 = F).
- **0x3BAE — P4X/PT/VT3133 (15):** same **0x61/0x62/0x63**, 2 bits/16 KB, **no aux, no 0x52** (leaner).
- **0x3C50 — CX700/VX800/VX855/VX900 (4):** PAM-style regs **0x80/0x81/0x82/0x83** (C/D/E/F), 2 bits/16 KB;
  here E-segment *is* per-16 KB.

### SiS
- **0x3E04 — 5xx/6xx/7xx, 600+ (23):** read-enable reg **0x70/0x71** + write-enable reg **0x72/0x73**
  (same bit in each), bit per 16 KB. 0x70/0x72 = C+D, 0x71/0x73 = E (bits0-3) + F (bit4, one unit).
- **0x3EE6 / 0x3FB8 / 0x408A — 5596/5591/530/540/550, 5581/82/97/98, 5571 (byte-identical):** regs
  **0x70–0x76** nibble-paired (`A0`=bits7,5 / `0A`=bits3,1 = a read+write pair per 16 KB) + aux
  **0x48/0x49** (`aux=01`) per-region global enable.
- **0x415C — 5511:** same as above, shadow regs shifted to **0x80–0x86** (aux still 0x48/0x49).
- **0x422E — 496:** reg **0x44** (read-en) + reg **0x46** (write-en, mirror) + constant global op on
  **0x45** (`clr 06, set 07`); 64 KB granularity (two 16 KB regions share a bit).
- **0x4350 — 501:** nibble-paired regs **0x56/0x55/0x54** (C/D/E; hi-nibble=WE, lo-nibble=RE per 16 KB)
  + global enable **0x53** bit5 (C/D/E) / bit6 (F).

**Register-map summary:** VIA Apollo = 0x61/0x62/0x63 (+0x4E/0x4F/0x52 aux); VIA VX = 0x80–0x83; SiS
600+ = 0x70-0x73; SiS 55xx = 0x70–0x76 (or 0x80–0x86) + 0x48/0x49; SiS 496 = 0x44/0x45/0x46; SiS 501 =
0x53–0x56. All confirmed from the bytes; read-vs-write *labelling* of mirrored pairs is INFERRED.

## 7. ALi descriptor maps, the 0x3460 terminator, flag8/flag10

**Op semantics (verified from the apply loop @0x4A02):** each descriptor record is `[00][seg_hi][reclen][00]`
then a list of 4-byte config-ops **`[reg_lo][dev_flag][and_mask][or_mask]`**, terminated by `reg==0`.
Apply = PCI-BIOS read-modify-write byte: **`new = (old & ~and_mask) | (or_mask & and_mask)`** →
`or_mask==and_mask` **SETs** those bits, `or_mask==0x00` **CLEARs** them. **Device routing (@0x4A3C):**
`dev_flag==1` sends the write to the **companion/disambiguation device** (`cs:0xA0`), else the host
bridge (`cs:0x9E`); the register offset is `reg_lo` (8-bit) alone. This `dev_flag` is the byte the
VIA/SiS decode saw as `aux=01` (VIA 0x4E/0x4F, SiS 0x48/0x49 target the companion).

**ALi shadow maps** (all cover C0000-EFFFF via one bit / one 2-bit field per 16 KB):

| descriptor | chips | read-en | write-en | 3rd (cleared) attribute | style |
|---|---|---|---|---|---|
| 0x4422 | M1541 Aladdin V | 0x56/0x57 | 0x58/0x59 | 0x5A/0x5B (clear) | 1 bit/region ×3 regs |
| 0x44FC | M1511 Aladdin II | 0x4C/0x4D (R+W) | — | 0x4E (clear) + 0x4A const `set 06` | 1 bit/region |
| 0x461E | M1521/M1531 Aladdin III/IV | 0x4C/0x4D | 0x4E/0x4F | 0x50/0x51 (clear) | 1 bit/region ×3 |
| 0x46F8 | M162x/163x/164x Pro II-IV, i1 | 0x84-0x87 (2-bit=R+W) | — | — | 2-bit field/region |
| 0x4772 | M1651 Pro V, M1644 | 0x90-0x93 (2-bit=R+W) | — | — | 2-bit field/region |
| 0x4814 | M1451/M1489 | 0x13 (R+W) | — | 0x14 const `set 30`, 0x17 `set80/clr40` | 1 bit/region |

Notes: bit0=C0000 … bit7=DC000 in the C/D register, then a second register byte for E0000+. The "3rd
attribute cleared" register (0x5A/0x4E/0x50/0x17-bit6) is a per-region bit the driver clears to route
the region to DRAM (INFERRED: cacheable / PCI-forward / write-protect — datasheet role unconfirmed).
**Quirks:** 0x4772 aliases F4000/F8000/FC000 all to reg 0x93 bit[1:0] (F-segment enabled as one block —
quirk or table bug); 0x4814's E-block aliases onto reg 0x14 (also the global-enable reg) so only
C0000-DC000 have clean per-region bits; M1489 gets an extra reg-0x17 write @0x4A1B before the loop.

**0x3460 = the `00 00` end-of-table terminator, DEFINITIVE.** It is not code and not a shadow map — it
is the two zero bytes immediately after the detection table (which ends at its `vendor=0000` record
~0x345E). When the apply routine loads a descriptor pointer of 0x3460 its first test `ax=[si]; or ax,ax;
jz` sees `00 00` → **zero regions → nothing shadowed** (returns carry). The 64–67 "reject" chipsets
point here so that, even if reached, they shadow nothing. **Whether a refusal message is shown is
decided by flag10, not by this pointer.** (0x38BE and 0x3A02 are *real* tiny shadow maps, not rejects:
0x38BE = regs 0x41-0x45 2-bit fields; 0x3A02 = clear bit0 of reg 0xD8 per region.)

**flag10 (record +10) = disposition / message code** (dispatch @0x4D44):

| flag10 | action | message |
|---|---|---|
| 0 | supported, proceed silently | — |
| 1 | supported-but-**untested** — prompts, waits for a key, ESC aborts | "This chipset is untested! Mail me…" |
| 2 | reject | "…vendor doesn't offer the needed information" |
| 3 | reject | "…has no Shadow RAM" |
| 4 | reject | "The configuration mechanism … isn't supported" |
| 5 | reject | "…doesn't work as documented" |
| 6 | reject | "…no hostbridge as device 0 at bus 0" |

All ALi parts are flag10 ∈ {0 (Aladdin II-V, Pro II-V), 1 (M1451/M1489, untested-prompt)}.

**flag8 (record +8) = MTRR write-back cacheability gate** (verified @0x041C → routine @0x4A6F). flag8≠0
means "this platform has P6-style MTRRs → after enabling shadow, mark C0000-EFFFF **Write-Back
cacheable**". The routine: `rdmsr 0x2FF` (IA32_MTRR_DEF_TYPE), clear CR0.CD + `wbinvd` + reload CR3,
disable MTRRs, walk a **second descriptor table @0x48EE** whose "registers" are MTRR MSRs **0x268-0x26F**
(fixed-range MTRRfix4K_C0000…F8000) writing memory-type **0x06 (WB)** into each sub-field, then
re-enable MTRRs / restore CR0. It is **independent of the shadow register layout** (the descriptor
pointer selects that) — proof: Intel 430FX/HX/VX/TX carry flag8=0 while 440LX/BX/GX carry flag8=1, all
sharing descriptor 0x3616. So flag8 tracks CPU generation (MTRR-capable), not chipset register map.

## Status: LIFTED (commit ece1b0f, 2026-07-06)

**All 24 descriptor families + the full 284-chipset detection table are implemented** in `rampage-jit/
ck_pci.c` (+ generated `ck_pci_data.h` via `tools/mkpcidata.py`). PCI BIOS INT 1Ah transport; the apply
routine is the exact +0x4A02 RMW; detection returns `ops_pci`, wired into `ck286_table[]` under the
`PCI=1` build knob so the existing verify-gated `chipset_umb_provision → uma_find` pipeline consumes it
unchanged. `test_pci.c` = 24/24 host goldens (Intel PAM / i810 / VIA / ALi exact register writes, reject,
disambiguation, full provision integration). Lean resident stays byte-identical (21400); the +10 KB PCI
table lives entirely in the INIT-reclaimed CHIP blob (0 resident bytes). `flag8` MTRR-WB deferred (UMBs
correct-but-uncached).

**SILICON-PROVEN on 86Box (2026-07-06).** `rampage-jit/pciwr.c` (links the real `ck_pci.c`) on an
emulated Intel **430VX** Pentium (86Box machine `430vx`, Award BIOS):
```
PCI host bridge = 8086:7030          <- 82437VX TSC, the exact ID in our table
matched PCI shadow chipset; shadow_regions=12
D000/D400/D800/DC00: shadow RW OK - writable RAM (UMB)
RESULT: 4/4 D-segment regions became R/W UMBs
```
The full path ran on modelled silicon: PCI BIOS `INT 1Ah` read the host bridge (`8086:7030`),
`ops_pci.probe()` matched via the detection table + PIIX3 (`0x7000`) disambiguation → PAM descriptor 2,
and the descriptor-driven apply turned all four D-segment blocks into genuine R/W DRAM. Like SCAMP, the
PCI path is now proven end-to-end on emulated silicon. (Harness note: the Intel **Endeavor** i430FX PnP
BIOS hangs headless at a `Press F1`/ESCD prompt — use an **Award** board like `430vx`, `gfxcard=et4000ax`
not `cl_gd5428`, keep the FreeDOS `SHELL=` line, end FDAUTO with `FDAPM POWEROFF`. Profile `/tmp/xmm286pcivx`.)

## Original lift plan (for reference)

The mechanism maps cleanly onto our existing `ck_shadow.c` descriptor engine. A phased lift:

1. **PCI-BIOS transport class** (new): `INT 1Ah` B101 present, B108/B10B read/write config byte, B102
   find-device. Small, portable across config mechanisms, and the gateway to every PCI chipset — the
   analogue of adding TACT's word bus, but opening a whole era.
2. **Detection**: read host bridge (bus0/dev0 vendor+device), match a small table with the
   **disambiguation second-device** check (PIIX/PIIX3/PIIX4). We need only the chipsets 86Box models to
   start, not all 284.
3. **The Intel 430/440 PAM recipe first** (descriptor 0x3616): per 16 KB block, RMW the PAM register
   (0x5A-0x5D) nibble to `0x3` (RE+WE); for E0000-EFFFF also set PIIX 0x69 bit3 + clear PIIX 0x4E bit6.
   This is a direct region→(reg,mask) descriptor — the same shape as our engine, with our write/read-back
   VERIFY as the identical safety backstop. **These are the most common Pentium/PII chipsets AND the ones
   86Box models (i430FX/HX/VX, i440BX), so — unlike TACT — this is emulator-validatable end-to-end like
   SCAMP was.**
4. Later families are cheap once the transport exists: they're the same PAM semantics at a different
   register base (0x90/0x80/0x40) or the same table-driven RMW for VIA (0x61-0x63) / SiS (0x70-0x76) /
   ALi (0x4C-0x51). Optional: the flag8 MTRR-WB pass (mark UMBs cacheable on P6+) — a nice-to-have.

**Fit & payoff:** extends XMMx86 chipset-UMB coverage from 286/386 ISA chipsets to the **entire PCI
era** — the biggest coverage jump available, squarely inside the "386+" half of the one-binary charter,
and (via the Intel PAM path) the first PCI-era capability we could prove on emulated silicon.

## Provenance & method

RE of hardware-register facts for interoperability under **EU SW Directive Art. 5–6**. Binary
`artifacts/umbpci/e/UMBPCI.SYS` (gitignored). Method: static disassembly (`ndisasm -b16`, matched
`-o/-e`) + structural byte analysis, cross-verified across the apply routine (@0x4A02) and the descriptor
tables. Foundational analysis + synthesis by the session; four regions (INIT/resident flow, apply+Intel
descriptors, VIA/SiS, ALi+dispatch) disassembled in parallel and reconciled. `[INFERRED]` marks every
claim not directly cited to a code offset or descriptor byte (chiefly: PIIX/companion register bit
names, and the read-vs-write labelling of mirrored register pairs). _Record completed 2026-07-06._
