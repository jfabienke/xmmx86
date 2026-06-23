#!/bin/sh
# ============================================================================
# build_loadhigh.sh - reproducible build of the #67 load-high XMMX86.SYS
#
# The driver is two parts:
#   1. a relocatable ENGINE blob (xmmeng.asm + the C engine + movers), linked as
#      a base-0 raw bin -- every absolute reference is 0-based;
#   2. a low STUB (xmmx86.asm) that incbin's the blob + an in-place reloc table
#      and, at DEVICE= INIT, either copies the engine into a verified UMB
#      (-dLOADHIGH) or relocates it in place and runs it low (default).
#
# The reloc table is derived by linking the engine at three bases and recording
# every word that shifts by the base delta in BOTH steps (an absolute ref).
#
# Usage:
#   ./build_loadhigh.sh            -> default (low: relocate in place, run low)
#   ./build_loadhigh.sh LOADHIGH   -> opt-in (verify+claim a UMB, load high)
#
# Requires Open Watcom (wcc/wlink) + NASM on PATH and $WATCOM set, e.g.:
#   export WATCOM=~/Development/macos-open-watcom/open-watcom-v2/rel
#   export PATH=$WATCOM/armo64:$PATH INCLUDE=$WATCOM/h
# ============================================================================
set -e
cd "$(dirname "$0")"

CFLAGS="-ms -0 -s -zq"
CENG="xms_core xms_a20 xms_hma xms_emb xms_umb ext_mem gxfer xms_loadall mm_provider ck_io"
LIBP="$WATCOM/lib286/dos"
ENGOBJS="xmmeng.obj,xms_core.obj,xms_a20.obj,xms_hma.obj,xms_emb.obj,xms_umb.obj,ext_mem.obj,gxfer.obj,xms_loadall.obj,loadall.obj,unreal.obj,mm_provider.obj,ck_io.obj,ckhigh.obj"

# 1. engine objects (C + asm)
for c in $CENG; do wcc $CFLAGS -fo=$c.obj $c.c; done
nasm -f obj loadall.asm -o loadall.obj
nasm -f obj unreal.asm  -o unreal.obj
nasm -f obj ckhigh.asm  -o ckhigh.obj
nasm -f obj xmmeng.asm  -o xmmeng.obj

# 2. link the engine blob at three bases. ITEXT goes right after CODE so
#    xms_driver_init (lazy, post-boot) stays resident, ahead of DATA/BSS, and
#    _end (= DGROUP size) covers the whole resident extent. wlink rejects
#    OFFSET=0, so base 0 uses no OFFSET clause.
link_eng() {   # $1=output bin   $2=OFFSET clause ("" for base 0)   $3=map opt
  wlink op quiet $3 ORDER CLNAME CODE $2 CLNAME ITEXT CLNAME DATA CLNAME BSS \
        format raw bin name "$1" libpath "$LIBP" library clibs file "$ENGOBJS"
}
link_eng xmmeng.bin   ""             "op map=xmmeng.map"
link_eng eng_800.bin  "OFFSET=0x800" ""
link_eng eng_1000.bin "OFFSET=0x1000" ""

# 3. derive the in-place reloc table (offsets of words that move with the base)
python3 - <<'PY'
def rd(p):
    return open(p, "rb").read()
b0, b8, b16 = rd("xmmeng.bin"), rd("eng_800.bin"), rd("eng_1000.bin")
n = min(len(b0), len(b8), len(b16))
def w(b, i): return b[i] | (b[i+1] << 8)
out = bytearray()
cnt = 0
for i in range(0, n - 1):
    v0, v8, v16 = w(b0, i), w(b8, i), w(b16, i)
    if (v8 - v0) & 0xFFFF == 0x800 and (v16 - v0) & 0xFFFF == 0x1000:
        out += bytes((i & 0xFF, (i >> 8) & 0xFF))
        cnt += 1
open("reloc.bin", "wb").write(out)
print("reloc entries:", cnt, " engine bytes:", len(b0))
PY

# 4. resident engine extent = DGROUP size (end of BSS) from the map
ENG_END=0x$(grep -i '^DGROUP' xmmeng.map | awk '{print $3}')
echo "ENG_END = $ENG_END"

# 5. assemble + link the low stub (incbin xmmeng.bin + reloc.bin)
HIGH=""
[ "$1" = "LOADHIGH" ] && HIGH="-dLOADHIGH"
[ -n "$LHTRACE" ] && HIGH="$HIGH -dLHTRACE"   # optional #67 stub trace (ports 80h/E9h)
[ -n "$NASMEXTRA" ] && HIGH="$HIGH $NASMEXTRA" # optional extra stub defines (e.g. UMA bounds)
nasm -f obj -dENG_END=$ENG_END $HIGH xmmx86.asm -o xmmx86.obj
wlink op quiet ORDER CLNAME CODE CLNAME ITEXT format raw bin name xmmx86.sys file xmmx86.obj

echo "built xmmx86.sys ($(wc -c < xmmx86.sys) bytes)  mode=${1:-LOW}"
