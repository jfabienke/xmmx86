#!/bin/sh
# ============================================================================
# build_loadhigh.sh - reproducible build of the tier-tailored XMMX86.SYS (#77)
#
# The driver carries THREE base-0 engine blobs -- one per CPU tier -- plus a
# per-tier reloc table, all incbin'd into a low STUB (xmmx86.asm). At DEVICE=
# INIT the stub detects the CPU and places ONLY the matching blob (the others +
# the init code are reclaimed):
#   tier 0 (8086): UMB-only            -- xms_core/a20/umb/provider/io
#   tier 1 (286) : + EMB/HMA + LOADALL -- + emb/hma/ext_mem/gxfer/loadall
#   tier 2 (386) : + super-fns/unreal  -- + unreal, super-fns; NO LOADALL
# ck_cpu_type (ckcpu.asm) is shared by tiers 1/2; the LOADALL mover (loadall.asm)
# is tier-1-only; unreal.asm is tier-2-only.
#
# Each tier blob is linked base-0 raw bin and its reloc table is derived by
# linking at three bases and recording every word that shifts with the base.
#
# Usage:
#   ./build_loadhigh.sh            -> default (low: relocate+copy-down, run low)
#   ./build_loadhigh.sh LOADHIGH   -> opt-in (verify+claim a UMB, load high)
#
# Requires Open Watcom (wcc/wlink) + NASM on PATH and $WATCOM set.
# ============================================================================
set -e
cd "$(dirname "$0")"

CFLAGS="-ms -0 -s -zq"
LIBP="$WATCOM/lib286/dos"

# shared, tier-independent asm objects
nasm -f obj loadall.asm -o loadall.obj      # 286 LOADALL mover (tier 1)
nasm -f obj unreal.asm  -o unreal.obj        # 386 unreal mover  (tier 2)
nasm -f obj ckcpu.asm   -o ckcpu.obj         # CPU probe         (tiers 1,2)
nasm -f obj ckhigh.asm  -o ckhigh.obj        # running_high      (all tiers)

# wlink a base-0 raw-bin blob. ITEXT after CODE so the lazy init code stays
# resident ahead of DATA/BSS and _end (DGROUP) covers the whole resident extent.
link_eng() {   # $1=out  $2=OFFSET clause ("" for base 0)  $3=map opt  $4=objs
  wlink op quiet $3 ORDER CLNAME CODE $2 CLNAME ITEXT CLNAME DATA CLNAME BSS \
        format raw bin name "$1" libpath "$LIBP" library clibs file "$4"
}

derive_reloc() {  # $1=base0 $2=base+0x800 $3=base+0x1000 $4=out
  B0="$1" B8="$2" B16="$3" OUT="$4" python3 -c '
import os
def rd(p): return open(p,"rb").read()
b0,b8,b16 = rd(os.environ["B0"]), rd(os.environ["B8"]), rd(os.environ["B16"])
n = min(len(b0), len(b8), len(b16))
def w(b,i): return b[i] | (b[i+1] << 8)
out = bytearray(); cnt = 0
for i in range(0, n - 1):
    v0,v8,v16 = w(b0,i), w(b8,i), w(b16,i)
    if (v8 - v0) & 0xFFFF == 0x800 and (v16 - v0) & 0xFFFF == 0x1000:
        out += bytes((i & 0xFF, (i >> 8) & 0xFF)); cnt += 1
open(os.environ["OUT"], "wb").write(out)
print("  %s: %d reloc entries, %d engine bytes" % (os.environ["OUT"], cnt, len(b0)))
'
}

build_tier() {  # $1=tier  $2=C source list (space)  $3=link objs (comma)  $4=xmmeng extra-defs
  T="$1"
  for c in $2; do wcc $CFLAGS -dXMM_TIER=$T -fo=$c.t$T.obj $c.c; done
  nasm -f obj -dXMM_TIER=$T $4 xmmeng.asm -o xmmeng.t$T.obj
  link_eng eng_t$T.bin    ""              "op map=eng_t$T.map" "$3"
  link_eng eng_t${T}a.bin "OFFSET=0x800"  ""                   "$3"
  link_eng eng_t${T}b.bin "OFFSET=0x1000" ""                   "$3"
  derive_reloc eng_t$T.bin eng_t${T}a.bin eng_t${T}b.bin reloc_t$T.bin
}

# EMS provider (LIM 4.0) is tier-0-only and opt-in: `EMS=1 ./build_loadhigh.sh`.
# It is built as its OWN base-0 blob (eng_ems.bin + reloc_ems.bin), NOT welded
# into the tier-0 engine, so the low stub can place it only when INIT recognizes
# a board and reclaim the whole blob (its own DGROUP, ~10 KB) otherwise. tiers
# 1/2 and the tier-0 XMS engine are unchanged; only the low stub is built -dEMS.
# The blob build itself is below (after the tier engines).
EMS_STUB=""

echo "== tier 0 (8086): UMB-only =="
build_tier 0 \
  "xms_core xms_a20 xms_umb mm_provider ck_io" \
  "xmmeng.t0.obj,xms_core.t0.obj,xms_a20.t0.obj,xms_umb.t0.obj,mm_provider.t0.obj,ck_io.t0.obj,ckhigh.obj" \
  ""

echo "== tier 1 (286): +EMB/HMA/LOADALL =="
build_tier 1 \
  "xms_core xms_a20 xms_hma xms_emb xms_umb ext_mem gxfer xms_loadall mm_provider ck_io" \
  "xmmeng.t1.obj,xms_core.t1.obj,xms_a20.t1.obj,xms_hma.t1.obj,xms_emb.t1.obj,xms_umb.t1.obj,ext_mem.t1.obj,gxfer.t1.obj,xms_loadall.t1.obj,loadall.obj,ckcpu.obj,ckhigh.obj,mm_provider.t1.obj,ck_io.t1.obj" \
  ""

echo "== tier 2 (386): +super-fns/unreal, -LOADALL =="
build_tier 2 \
  "xms_core xms_a20 xms_hma xms_emb xms_umb ext_mem gxfer mm_provider ck_io" \
  "xmmeng.t2.obj,xms_core.t2.obj,xms_a20.t2.obj,xms_hma.t2.obj,xms_emb.t2.obj,xms_umb.t2.obj,ext_mem.t2.obj,gxfer.t2.obj,unreal.obj,ckcpu.obj,ckhigh.obj,mm_provider.t2.obj,ck_io.t2.obj" \
  ""

# --- the separate tier-0 EMS blob (EMS=1): its own base-0 blob + reloc table,
#     placed by the stub only when a board is found (else reclaimed). ems_head
#     is linked FIRST so its entry table is at the blob base (offset 0). ---
if [ -n "$EMS" ]; then
  echo "== EMS: building the separate tier-0 EMS blob =="
  for c in ems_core ems_move ems_conv ems_board ems_provider board jit board_detect ck_io; do
    wcc $CFLAGS -dXMM_TIER=0 -fo=$c.ems.obj $c.c
  done
  nasm -f obj -dXMM_TIER=0 ems67.asm    -o ems67.obj
  nasm -f obj -dXMM_TIER=0 ems_head.asm -o ems_head.obj
  EMSOBJS="ems_head.obj,ems67.obj,ems_core.ems.obj,ems_move.ems.obj,ems_conv.ems.obj,ems_board.ems.obj,ems_provider.ems.obj,board.ems.obj,jit.ems.obj,board_detect.ems.obj,ck_io.ems.obj"
  link_eng eng_ems.bin  ""             "op map=eng_ems.map" "$EMSOBJS"
  link_eng eng_emsa.bin "OFFSET=0x800"  ""                  "$EMSOBJS"
  link_eng eng_emsb.bin "OFFSET=0x1000" ""                  "$EMSOBJS"
  derive_reloc eng_ems.bin eng_emsa.bin eng_emsb.bin reloc_ems.bin
  EMS_END=0x$(grep -i '^DGROUP' eng_ems.map | awk '{print $3}')
  echo "ENG_END_EMS=$EMS_END  ($(wc -c < eng_ems.bin) blob bytes)"
  EMS_STUB="-dEMS -dENG_END_EMS=$EMS_END"
fi

# per-tier resident extent = DGROUP size (end of BSS) from each map
E0=0x$(grep -i '^DGROUP' eng_t0.map | awk '{print $3}')
E1=0x$(grep -i '^DGROUP' eng_t1.map | awk '{print $3}')
E2=0x$(grep -i '^DGROUP' eng_t2.map | awk '{print $3}')
echo "ENG_END: tier0=$E0  tier1=$E1  tier2=$E2"

# assemble + link the low stub (incbin eng_t{0,1,2}.bin + reloc_t{0,1,2}.bin)
HIGH=""
[ "$1" = "LOADHIGH" ] && HIGH="-dLOADHIGH"
[ -n "$LHTRACE" ] && HIGH="$HIGH -dLHTRACE"
[ -n "$NASMEXTRA" ] && HIGH="$HIGH $NASMEXTRA"
nasm -f obj -dENG_END0=$E0 -dENG_END1=$E1 -dENG_END2=$E2 $EMS_STUB $HIGH xmmx86.asm -o xmmx86.obj
wlink op quiet ORDER CLNAME CODE CLNAME ITEXT format raw bin name xmmx86.sys file xmmx86.obj

echo "built xmmx86.sys ($(wc -c < xmmx86.sys) bytes)  mode=${1:-LOW}${EMS:+  EMS=on}"

# tidy the per-tier intermediates (keep the maps + reloc/bin for inspection;
# keep eng_ems.bin + reloc_ems.bin -- the stub incbin's them)
rm -f *.t0.obj *.t1.obj *.t2.obj eng_t0a.bin eng_t0b.bin eng_t1a.bin eng_t1b.bin eng_t2a.bin eng_t2b.bin
rm -f *.ems.obj eng_emsa.bin eng_emsb.bin
