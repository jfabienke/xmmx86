#!/bin/sh
# ----------------------------------------------------------------------------
# qemu_run.sh - run the rampage-jit DOS binaries on emulated x86
#
# Builds a bootable FreeDOS floppy (from a FreeDOS x86BOOT.img), injects our
# binaries + an AUTOEXEC that runs them into RESULT.TXT and powers off, boots
# qemu-system-i386 headless, then prints RESULT.TXT read back off the image.
#
# Needs: qemu-system-i386, mtools (mcopy/mtype), and a FreeDOS boot floppy.
#   Get one from the FreeDOS 1.3 Floppy Edition (144m/x86BOOT.img):
#     curl -LO https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/distributions/1.3/official/FD13-FloppyEdition.zip
#     unzip FD13-FloppyEdition.zip 144m/x86BOOT.img
#   then: FD_BOOT=144m/x86BOOT.img sh qemu_run.sh
# ----------------------------------------------------------------------------
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
FD_BOOT="${FD_BOOT:-/tmp/144m/x86BOOT.img}"
IMG="$(mktemp -t rampage_fd.XXXXXX).img"

[ -f "$FD_BOOT" ] || { echo "FreeDOS boot floppy not found: $FD_BOOT (see header)"; exit 1; }
cp "$FD_BOOT" "$IMG"

# boot config: skip the installer menu, run our batch
printf 'LASTDRIVE=Z\r\nFILES=40\r\nBUFFERS=20\r\nSHELL=\\FREEDOS\\BIN\\COMMAND.COM \\FREEDOS\\BIN /E:2048 /P=\\FDAUTO.BAT\r\n' > "$IMG.cfg"
mcopy -o -i "$IMG" "$IMG.cfg" ::/FDCONFIG.SYS
mcopy -t -o -i "$IMG" "$HERE/qemu_autoexec.bat" ::/FDAUTO.BAT
mcopy -o -i "$IMG" "$HERE/test.exe" "$HERE/provtest.exe" "$HERE/umascan.exe" \
                   "$HERE/ckdetect.exe" "$HERE/mmprobe.exe" "$HERE/mmtsr.com" ::/

echo "booting FreeDOS (qemu-system-i386, TCG, headless)..."
qemu-system-i386 -m 16 -drive file="$IMG",format=raw,if=floppy -boot a \
                 -display none -no-reboot -rtc base=localtime

echo "=== RESULT.TXT ==="
mtype -i "$IMG" ::/RESULT.TXT | tr -d '\r'
rm -f "$IMG" "$IMG.cfg"
