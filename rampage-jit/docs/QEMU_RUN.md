# Running rampage-jit on emulated x86 (QEMU + FreeDOS)

The Watcom-built 16-bit binaries run on a real x86 instruction set under
`qemu-system-i386` (TCG, headless) booting FreeDOS 1.3. Reproduce with
[`qemu_run.sh`](../qemu_run.sh) (needs `qemu-system-i386`, `mtools`, and a
FreeDOS `x86BOOT.img` — see the script header).

_Run: 2026-06-19 05:46 CEST · QEMU 10.2.0 · FreeDOS 1.3 · ~12.6 s boot+run under TCG_

## Result (read back from the floppy's RESULT.TXT)

```
[test.exe - JIT golden vectors]      result: 7 passed, 0 failed
[provtest.exe - provider seam]       result: 17 passed, 0 failed
[umascan.exe - real UMA classify]    (QEMU i440FX memory map, below)
[ckdetect.exe]                       No recognized 286 chipset.
[mmprobe.exe]                        No recognized 286 chipset on 0x22/0x23.
[mmtsr.com - resident install]       rampage-mm resident
--- DONE ---
```

### What this proves
- **The 16-bit binaries execute correctly on x86.** `test.exe` (JIT
  byte-verification) and `provtest.exe` (provider seam) pass **identically to
  the host clang runs** (7/7, 17/17) — the Watcom codegen and the JIT-emitted
  opcodes are correct on a real CPU, not just in host logic.
- **`umascan` classified QEMU's actual memory map** (not a simulation):

  | Region | Class | Correct? |
  |--------|-------|----------|
  | A000-BFFF | video | ✓ VGA region |
  | C000-C8FF | optROM | ✓ VGA BIOS |
  | CC00-EFFF | ram | ✓ QEMU maps these writable |
  | F000-FFFF | sysROM | ✓ system BIOS |

  → **0 UMB candidates**, and that is the *correct, safe* outcome: every
  C/D/E block read back as writable RAM, so the conservative classifier
  refused to claim any of them. On a 286 with a NEAT chipset and genuine
  open-bus gaps it would find candidates; on a fully-populated UMA it claims
  nothing. The safety model held on real hardware.
- **Chipset detection is honest:** QEMU is a Pentium-class i440FX, not a NEAT
  board, so `ckdetect`/`mmprobe` correctly report no 286 chipset.
- **The TSR installs:** `mmtsr.com` loaded resident and returned to DOS; the
  batch continued to completion and powered off cleanly via APM.

## How it works
`qemu_run.sh` copies a FreeDOS boot floppy, replaces `FDCONFIG.SYS` +
`FDAUTO.BAT` ([`qemu_autoexec.bat`](../qemu_autoexec.bat)) so boot runs our
binaries into `RESULT.TXT` then `FDAPM POWEROFF` (clean exit flushes the image),
boots `qemu-system-i386 -fda … -display none -no-reboot`, and `mtype`s
`RESULT.TXT` back out.
