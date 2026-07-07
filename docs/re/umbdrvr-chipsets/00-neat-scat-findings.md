# UMB_DRVR.SYS 5.22 (Christopher Blum, 1992-02-20) — NEAT/SCAT RE

DOS char driver `$UMBXXX0`, 14054 B. Chipset chosen by `/C=NN` (NEAT=01, SCAT=05).
Disasm: `ndisasm -b16 -o0`. C&T index/data via ports 0x22 (index) / 0x23 (data).

## C&T register I/O helpers (confirmed == our legacy_read/write_default)
- write_ct_reg @0x116D: AH=index→0x22, AL=value→0x23 (called as `mov ax,IIVV; call 0x116d`)
- read_ct_reg  @0x117E: AH=index→0x22, IN AL←0x23
- Every I/O followed by `EB00 EB00` (two `jmp $+2`) = ISA I/O settle delay.

## NEAT handler (/C=01, @0x118D)
READS (survey): RB1 0x65, RB3 0x67, RB4 0x68, RB5 0x69, RB6 0x6a, **RB7 0x6b**, RB9 0x6d.
Detect gate: RB1 bits 2,3 (ROMC0|ROMD0) both set; RB3==0; low-nibble checks on RB4/RB5.
INT 15h (AH=88h, ext mem size): if <=0x180 KB, clears **RB7 bit 6** in the value to write.
WRITES (cli…sti critical section @0x1279):
  - RB1 0x65 = 0x0F   (ROM off C/D/E, shadow R/W)   ← matches ck286 neat_shadow_set
  - RB4 0x68 = 0xFF   (SHEN C0000-DFFFF, per-16K)   ← matches
  - RB5 0x69 = 0xFF   (SHEN E0000-FFFFF, per-16K)   ← matches
  - **RB7 0x6b = <computed bank-enable>**           ← *** WE DO NOT WRITE THIS ***
  then restores RB1/RB4/RB5/RB7 to the computed FINAL protection state.

## SCAT handler (/C=05, @0x17xx-0x18xx)
READS (survey/policy): version, DRAM cfg, **EXTENDED_BOUNDARY 0x4E (tests bit 0x40)**,
  low-nibble==3 checks (the "exactly-1MB relocation" detection from the DOC).
WRITES (cli…sti @0x187B):
  - ROM 0x48 = 0x00     ← matches ck286 scat_shadow_set
  - WP  0x49 = 0x00     ← matches (RW)
  - SHEN 0x4B = 0xFF, 0x4C … (per-16K)  ← matches
  - 0x4E is READ ONLY here (policy), NOT written → consistent with DOC
    "no relocation on >1MB systems".

## Verdict
- SHADOW/ROM/WP register model CONFIRMED correct for BOTH families (our writes == driver's writes).
- **NEAT: our writes are INCOMPLETE — we omit RB7 (0x6b) bank-enable**, which the driver
  programs (memory-size-gated). This is the prime suspect for the RO shadow on 86Box:
  the bank-enable likely routes writable DRAM behind the shadowed UMA.
- SCAT: our *writes* match; the driver only READS 0x4D/0x4E for policy. So SCAT RO on
  86Box is more likely an emulator DRAM-population detail than a missing write — but the
  driver's read-and-decide logic (which we skip) is what makes it robust across configs.
- Both handlers survey the memory/bank-config registers before touching shadow; our
  implementation shadow-enables blind. That is the real correctness gap.
