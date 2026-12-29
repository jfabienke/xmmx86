#!/bin/sh
#============================================================================
# tools/rm_smoke.sh - Run hardened real-mode QEMU smoke test against XMMX86.SYS
#
# Usage: ./tools/rm_smoke.sh [path/to/xmmx86.sys]
#============================================================================
set -e

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
if [ $# -ge 1 ]; then
    SYS_ARG="$1"
    case "$SYS_ARG" in
        /*) SYS="$SYS_ARG" ;;
        *)  SYS="$(pwd)/$SYS_ARG" ;;
    esac
else
    SYS="$REPO_ROOT/xmmx86.sys"
fi

[ -f "$SYS" ] || { echo "ERROR: $SYS not found"; exit 1; }
SZ="$(wc -c < "$SYS" | tr -d ' ')"
if [ "$SZ" -ge 65536 ]; then
    echo "ERROR: $SYS is $SZ bytes (>= 65536 byte real-mode .SYS limit)"
    exit 1
fi

command -v nasm >/dev/null 2>&1 || { echo "ERROR: nasm not found"; exit 1; }
command -v qemu-system-i386 >/dev/null 2>&1 || { echo "ERROR: qemu-system-i386 not found"; exit 1; }
command -v python3 >/dev/null 2>&1 || { echo "ERROR: python3 not found"; exit 1; }

cd "$REPO_ROOT"
TMPDIR="$(mktemp -d -t xmmx86_rm_smoke.XXXXXX)"
trap 'rm -rf "$TMPDIR"' EXIT

# Derive exact minimum tier-2 low resident-end from eng_t2.map when testing the
# current workspace build (init_base 0x035C + DGROUP end), else fallback to
# 0x3B00 (MR7). Canonicalize both paths so ./xmmx86.sys matches xmmx86.sys!
MIN_RES_END="0x3B00"
SYS_REAL="$(python3 -c 'import os,sys; print(os.path.realpath(sys.argv[1]))' "$SYS")"
REPO_SYS_REAL="$(python3 -c 'import os,sys; print(os.path.realpath(sys.argv[1]))' "$REPO_ROOT/xmmx86.sys" 2>/dev/null || true)"
if [ "$SYS_REAL" = "$REPO_SYS_REAL" ] && [ -f "eng_t2.map" ]; then
    T2DGROUP="$(grep -i '^DGROUP' eng_t2.map | awk '{print $3}')"
    if [ -n "$T2DGROUP" ]; then
        MIN_RES_END="$(python3 -c "print(hex(0x35C + int('$T2DGROUP', 16)))")"
    fi
fi

nasm -f bin -dMIN_RES_END="$MIN_RES_END" tools/rm_smoke.asm -o "$TMPDIR/harness.bin"
# Assemble 1.44 MB floppy image: LBA 0..8 = harness (4608 B), LBA 9.. = xmmx86.sys
dd if=/dev/zero of="$TMPDIR/floppy.img" bs=512 count=2880 status=none
dd if="$TMPDIR/harness.bin" of="$TMPDIR/floppy.img" bs=512 conv=notrunc status=none
dd if="$SYS" of="$TMPDIR/floppy.img" bs=512 seek=9 conv=notrunc status=none

OUT="$TMPDIR/serial.log"
set +e
python3 - "$TMPDIR/floppy.img" "$OUT" <<'PY'
import subprocess, sys
cmd = [
    "qemu-system-i386",
    "-machine", "pc", "-cpu", "486", "-m", "8M",
    "-drive", f"format=raw,file={sys.argv[1]},if=floppy",
    "-boot", "a",
    "-device", "isa-debug-exit,iobase=0xf4,iosize=0x04",
    "-debugcon", f"file:{sys.argv[2]}",
    "-display", "none", "-no-reboot",
]
try:
    r = subprocess.run(cmd, timeout=15)
    sys.exit(r.returncode)
except subprocess.TimeoutExpired:
    print("ERROR: QEMU smoke test timed out after 15s", file=sys.stderr)
    sys.exit(124)
PY
RC=$?
set -e

[ -f "$OUT" ] && cat "$OUT"
if [ -f "$OUT" ] && grep -q "RESULT: ALL REAL-MODE CHECKS PASSED" "$OUT" && [ "$RC" -eq 1 ]; then
    exit 0
fi
echo "ERROR: real-mode smoke test failed (qemu exit=$RC)"
exit 1
