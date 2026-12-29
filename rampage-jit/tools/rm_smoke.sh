#!/bin/sh
#============================================================================
# tools/rm_smoke.sh - Run real-mode 16-bit QEMU smoke test against XMMX86.SYS
#
# Usage: ./tools/rm_smoke.sh [path/to/xmmx86.sys]
#============================================================================
set -e
cd "$(dirname "$0")/.."

SYS="${1:-xmmx86.sys}"
[ -f "$SYS" ] || { echo "ERROR: $SYS not found"; exit 1; }
command -v nasm >/dev/null 2>&1 || { echo "ERROR: nasm not found"; exit 1; }
command -v qemu-system-i386 >/dev/null 2>&1 || { echo "ERROR: qemu-system-i386 not found"; exit 1; }

TMPDIR="$(mktemp -d -t xmmx86_rm_smoke.XXXXXX)"
trap 'rm -rf "$TMPDIR"' EXIT

nasm -f bin tools/rm_smoke.asm -o "$TMPDIR/harness.bin"
# Assemble 1.44 MB floppy image: LBA 0..8 = harness (4608 B), LBA 9.. = xmmx86.sys
dd if=/dev/zero of="$TMPDIR/floppy.img" bs=512 count=2880 status=none
dd if="$TMPDIR/harness.bin" of="$TMPDIR/floppy.img" bs=512 conv=notrunc status=none
dd if="$SYS" of="$TMPDIR/floppy.img" bs=512 seek=9 conv=notrunc status=none

OUT="$TMPDIR/serial.log"
set +e
qemu-system-i386 \
    -machine pc -cpu 486 -m 8M \
    -drive format=raw,file="$TMPDIR/floppy.img",if=floppy \
    -boot a \
    -device isa-debug-exit,iobase=0xf4,iosize=0x04 \
    -debugcon file:"$OUT" \
    -display none -no-reboot
RC=$?
set -e

cat "$OUT"
if grep -q "RESULT: ALL REAL-MODE CHECKS PASSED" "$OUT" && [ "$RC" -eq 1 ]; then
    exit 0
fi
echo "ERROR: real-mode smoke test failed (qemu exit=$RC)"
exit 1
