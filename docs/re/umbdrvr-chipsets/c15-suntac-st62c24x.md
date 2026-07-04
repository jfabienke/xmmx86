# /C=15  Sun Electronics SUNTAC ST62C241 / ST62C251

- **CPU**: ST62C241 (286) / ST62C251 (286, 386SX)
- **Handler**: 0x2cef - 0x2fc6  (first instr `xor ah,ah` @0x2cef; ndisasm mis-aligns the
  boundary byte — re-disassemble `-o0x2cef`)
- **I/O port(s)**: **0xEC (index) / 0xED (data)** — 8-bit indexed.
  - write helper @0x24ca (shared w/ /C=11 handler): `xchg al,ah; OUT 0xEC=idx; xchg; OUT 0xED=val`
  - read  helper @0x24db: `mov al,ah; OUT 0xEC=idx; IN al,0xED`
  - local restore stub @0x2ef1: `OUT 0xEC=al; mov al,ah; OUT 0xED=ah`
  - Caller idiom: `mov ah,IDX; call 0x24db` (read) / `mov ax,IDXVAL; call 0x24ca` (write).
- **Detection/signature** (0x2cef-0x2d1d): **CONFIRMED**.
  - read reg **0x00** (chip ID); `cmp al,0x12` (ST62C241) or `cmp al,0x20` (ST62C251);
    neither → abort 0x10e5 (0x2cf4-0x2cfc).
  - read reg **0x06** → [0x2cea]/[0x2eda]; `test al,0x06` → if either bit set, **abort**
    (0x2d0a). Bits 1-2 of reg 0x06 = EMS/expanded mapping mode active; driver requires
    extended-memory mode only (matches DOC "configure for extended memory only").
  - Then decodes memory-config: `mov ah,al; shr al,3; and 3; (bit5→shr5 and 4); or` → if 0 abort.
    Result selects reg-0x10 seed **0x30** (default) or **0x38** if code==2/6 → [0x2cee].
- **Shadow-enable**: 16K granularity C0000-DFFFF, 32K granularity E0000-FFFFF (DOC).
  Master enable = reg **0x06** bit0 (`or al,0x01`, written @0x2df0-0x2df7). Page map lives in
  regs **0x10-0x17** (8 regs = the A0000-FFFFF 16K/32K window descriptors), programmed in the
  loop @0x2e0d (`mov ah,0x10; cx=8; ... inc ah`), seeded from [0x2cee] (0x30/0x38) and 0xC0
  page tags. A second selective pass @0x2e58-0x2e80 folds in the UMB bitmap [0x17f]/[0x180].
- **ROM-enable / protect**: protection regs **0x0a / 0x0b** (write-protect map, 16K blocks
  C-D). Enable-all-for-copy pass @0x2dfa: reg 0x0a=0x66, reg 0x0b=0x66. Final protect pass
  @0x2e49: reg 0x0a=[0x2ceb], reg 0x0b=[0x2cec], built from the UMB bitmap so shadowed ROMs and
  the BIOS end up protected (bitmap loops @0x2d48-0x2d64 and @0x2e2c-0x2e47, granularity ror-by-4
  = 16K per nibble). All shadowed C-D ROMs and system BIOS always protected (DOC).
- **Write-protect / RW**: via regs 0x0a/0x0b as above; UMBs kept R/W are the blocks left clear
  in the protect bitmap. A0000-BFFFF never usable as UMB (DOC).
- **DRAM / memory-config**: reg **0x06** high bits (decoded @0x2d0e) select the remap/size mode;
  reg **0x10** seed [0x2cee] (0x30/0x38) carries the DRAM relocation base. The chipset ALWAYS
  remaps A0000-DFFFF to the top of memory, and remaps E0000-FFFFF there too if unshadowed; the
  driver must remove the E-F remap and consume extended memory to back the UMB area
  (extended-size adjust computed @0x2ea4-0x2ecb into [0x112], in 0x80/0x100 = 512K/1M-word units).
  A live BIOS/ROM shadow-vs-remap consistency check compares C000:0/E000:0 images
  (`repe cmpsw` @0x2d7e-0x2dca) using INT 21h AH=35h (get vector, ES @0x2d6e) to sample the
  installed handler — used to decide whether E0000/F0000 already holds a copied ROM (sets
  [0x17f]/[0x180] bit0/1 @0x2da2/0x2db0/0x2dd9/0x2de7).
- **EMS handling**: does NOT program an EMS frame — instead it *refuses* to run if the chip is
  in EMS/expanded mode (reg 0x06 bits 1-2, abort @0x2d0a). The separate cleanup table restores
  reg 0x06=0x00, reg 0x0a=0x88, reg 0x0b=0x88, reg 0x0c=0x02 (@0x2ed6 restore vector, installed
  at [0x172]=0x2ed6 @0x2ecf).
- **Notes / quirks**:
  - Newer AMI BIOSs relocate the video ROM before shadowing → fragmentation; DOC says disable
    CMOS video shadowing and let the driver shadow it.
  - Uses port 0xEC/0xED (shared with the /C=11 e88C311/411 handler helpers).
- **vs our ck286 model**: same indexed shape but ports **0xEC/0xED** and a chip-ID gate at
  reg 0x00 (0x12/0x20). Register map (0x00 ID, 0x06 master/mode, 0x0a-0x0b protect, 0x10-0x17
  page map) is entirely distinct from SCAT — would be a new descriptor, not a ck286 tweak.
- **Confidence**: CONFIRMED — ports, ID values 0x12/0x20, reg 0x06 EMS-mode gate, reg 0x0a/0x0b
  protect, reg 0x10-0x17 map, and restore values are all offset-cited. INFERRED: exact meaning
  of the reg-0x06 high-nibble→0x30/0x38 seed (relocation base) and the 32K E/F split bits.
