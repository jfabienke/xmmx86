#!/bin/sh
# ------------------------------------------------------------------------
# host_test.sh - build & run the JIT byte-verification on the host (CI)
#
# The JIT emitters are portable C, so the golden-vector check runs anywhere.
# This validates the emitted opcodes without Open Watcom, NASM, or hardware.
# (driver.asm and the on-hardware path are 16-bit/Watcom-only and excluded.)
# ------------------------------------------------------------------------
set -e
CC="${CC:-cc}"
T1="$(mktemp -t rampage_jit_test.XXXXXX)"
T2="$(mktemp -t rampage_prov_test.XXXXXX)"
trap 'rm -f "$T1" "$T2"' EXIT

echo "### emitter golden-vector test ###"
"$CC" -Wall -Wextra -std=c89 -o "$T1" jit.c jit_batch.c main.c
"$T1"

echo
echo "### provider/board-adapter seam test ###"
"$CC" -Wall -Wextra -std=c89 -o "$T2" mm_provider.c mm_adapt_board.c board.c jit.c test_provider.c
"$T2"

echo
echo "### lifted 286 chipset test ###"
T3="$(mktemp -t rampage_ck286_test.XXXXXX)"
T4="$(mktemp -t rampage_chipset_test.XXXXXX)"
trap 'rm -f "$T1" "$T2" "$T3" "$T4"' EXIT
"$CC" -Wall -Wextra -std=c89 -o "$T3" ck_io.c ck286.c test_ck286.c
"$T3"

echo
echo "### chipset-adapter seam test ###"
"$CC" -Wall -Wextra -std=c89 -o "$T4" \
    mm_provider.c mm_adapt_chipset.c mm_adapt_board.c board.c jit.c ck286.c ck_io.c test_chipset.c
"$T4"

echo
echo "### UMA scanner test ###"
T5="$(mktemp -t rampage_umamap_test.XXXXXX)"
trap 'rm -f "$T1" "$T2" "$T3" "$T4" "$T5"' EXIT
"$CC" -Wall -Wextra -std=c89 -o "$T5" \
    umamap.c uma_io.c mm_provider.c mm_adapt_chipset.c ck286.c ck_io.c test_umamap.c
"$T5"

echo
echo "### XMS A20 + HMA conformance test ###"
T6="$(mktemp -t rampage_xms_test.XXXXXX)"
trap 'rm -f "$T1" "$T2" "$T3" "$T4" "$T5" "$T6"' EXIT
"$CC" -Wall -Wextra -std=c89 -o "$T6" \
    xms_a20.c xms_hma.c mm_provider.c ck_io.c test_xms.c
"$T6"

echo
echo "### extended-memory sizing + provider test ###"
T7="$(mktemp -t rampage_extmem_test.XXXXXX)"
trap 'rm -f "$T1" "$T2" "$T3" "$T4" "$T5" "$T6" "$T7"' EXIT
"$CC" -Wall -Wextra -std=c89 -o "$T7" \
    ext_mem.c mm_provider.c test_extmem.c
"$T7"

echo
echo "### XMS EMB allocator + move test ###"
T8="$(mktemp -t rampage_xmsemb_test.XXXXXX)"
trap 'rm -f "$T1" "$T2" "$T3" "$T4" "$T5" "$T6" "$T7" "$T8"' EXIT
"$CC" -Wall -Wextra -std=c89 -o "$T8" \
    xms_emb.c gxfer.c xms_a20.c mm_provider.c ck_io.c \
    board.c jit.c xms_board_move.c test_xms_emb.c
"$T8"

echo
echo "### XMS UMB allocator test ###"
T10="$(mktemp -t rampage_xmsumb_test.XXXXXX)"
trap 'rm -f "$T1" "$T2" "$T3" "$T4" "$T5" "$T6" "$T7" "$T8" "$T10"' EXIT
"$CC" -Wall -Wextra -std=c89 -o "$T10" \
    xms_umb.c test_xms_umb.c
"$T10"

echo
echo "### LIM EMS 3.2 handle/page manager test ###"
TEMS="$(mktemp -t rampage_ems_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$TEMS" ems_core.c ems_move.c ems_conv.c test_ems.c
"$TEMS"
rm -f "$TEMS"

echo
echo "### INT 67h register marshalling (ems_dispatch) test ###"
TEMSD="$(mktemp -t rampage_emsdisp_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$TEMSD" ems_core.c ems_move.c ems_conv.c test_ems_disp.c
"$TEMSD"
rm -f "$TEMSD"

echo
echo "### EMS 4.0 handle names + directory (53h/54h) test ###"
TEMSN="$(mktemp -t rampage_emsname_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$TEMSN" ems_core.c ems_move.c ems_conv.c test_ems_name.c
"$TEMSN"
rm -f "$TEMSN"

echo
echo "### EMS 4.0 Move/Exchange region (57h) test ###"
TEMSM="$(mktemp -t rampage_emsmove_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$TEMSM" ems_core.c ems_move.c ems_conv.c test_ems_move.c
"$TEMSM"
rm -f "$TEMSM"

echo
echo "### ems_conv copy port equivalence test ###"
TEMSC="$(mktemp -t rampage_emsconv_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$TEMSC" ems_core.c ems_move.c ems_conv.c test_ems_conv.c
"$TEMSC"
rm -f "$TEMSC"

echo
echo "### EMS backend over the board JIT test ###"
TEMSB="$(mktemp -t rampage_emsboard_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$TEMSB" ems_core.c ems_move.c ems_conv.c ems_board.c board.c jit.c test_ems_board.c
"$TEMSB"
rm -f "$TEMSB"

echo
echo "### EMS provider INIT seeding test ###"
TEMSP="$(mktemp -t rampage_emsprov_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$TEMSP" ems_provider.c ems_board.c ems_core.c ems_move.c ems_conv.c board.c jit.c board_detect.c ck_io.c test_ems_provider.c
"$TEMSP"
rm -f "$TEMSP"

echo
echo "### board recognition (bd_detect/bd_probe) test ###"
TBD="$(mktemp -t rampage_boarddetect_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$TBD" board.c jit.c ck_io.c board_detect.c test_board_detect.c
"$TBD"
rm -f "$TBD"

echo
echo "### RAM-board extended-extent probe (cache_detect) test ###"
TCD="$(mktemp -t rampage_cachedetect_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$TCD" cache_detect.c test_cache_detect.c
"$TCD"
rm -f "$TCD"

echo
echo "### tier-0 EMS build inputs (compile + -dEMS assemble) ###"
EMSBOK=1
# Mirror build_loadhigh.sh's EMS object set exactly. ems_conv is deliberately NOT
# in this C list: it is target-implemented in asm (ems_conv_asm.asm, checked in
# the assemble block below) -- its C file holds only the host simulation and
# compiles to no target code under Watcom, so listing it here would misrepresent
# the target object set. (ems_conv.c's host sim is still exercised by the
# ems_conv equivalence + ems_provider tests above.)
for f in ems_core ems_move ems_board ems_provider board jit board_detect bd_io; do
    if "$CC" -Wall -Wextra -std=c89 -DXMM_TIER=0 -c "$f.c" -o "/tmp/rampage_$f.t0.o" 2>"/tmp/rampage_$f.err"; then
        echo "  $f.c: OK"
    else
        echo "  $f.c: FAIL"; cat "/tmp/rampage_$f.err"; EMSBOK=0
    fi
    rm -f "/tmp/rampage_$f.t0.o" "/tmp/rampage_$f.err"
done
if command -v nasm >/dev/null 2>&1; then
    nasm -f obj -dXMM_TIER=0 -dEMS ems67.asm  -o /tmp/rampage_ems67ems.obj  && echo "  ems67.asm -dEMS: OK"  || EMSBOK=0
    nasm -f obj -dXMM_TIER=0 -dEMS xmmeng.asm -o /tmp/rampage_xmmengems.obj && echo "  xmmeng.asm -dEMS: OK" || EMSBOK=0
    nasm -f obj -dXMM_TIER=0 ems_head.asm     -o /tmp/rampage_emshead.obj   && echo "  ems_head.asm: OK"     || EMSBOK=0
    nasm -f obj -dXMM_TIER=0 ems_conv_asm.asm -o /tmp/rampage_emsconv.obj   && echo "  ems_conv_asm.asm: OK" || EMSBOK=0
    rm -f /tmp/rampage_ems67ems.obj /tmp/rampage_xmmengems.obj /tmp/rampage_emshead.obj /tmp/rampage_emsconv.obj
else
    echo "  (nasm not on PATH; -dEMS asm checks skipped)"
fi
[ $EMSBOK = 1 ] && echo "tier-0 EMS build inputs OK" || echo "tier-0 EMS build inputs: FAILED"

echo
echo "### INT 67h trampoline + EMMXXXX0 device (NASM assemble check) ###"
if command -v nasm >/dev/null 2>&1; then
    nasm -f obj ems67.asm -o /tmp/rampage_ems67.obj && echo "ems67.asm: assembles OK"
    rm -f /tmp/rampage_ems67.obj
else
    echo "ems67.asm: skipped (nasm not on PATH)"
fi

echo
echo "### XMS dispatcher integration test ###"
T9="$(mktemp -t rampage_xmscore_test.XXXXXX)"
trap 'rm -f "$T1" "$T2" "$T3" "$T4" "$T5" "$T6" "$T7" "$T8" "$T9" "$T10"' EXIT
"$CC" -Wall -Wextra -std=c89 -o "$T9" \
    xms_core.c xms_a20.c xms_hma.c xms_emb.c xms_umb.c ext_mem.c mm_provider.c ck_io.c gxfer.c board.c jit.c xms_board_move.c test_xms_core.c
"$T9"

echo
echo "### XMS 8088/8086 degenerate-path test ###"
T15="$(mktemp -t rampage_xms8086_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$T15" \
    xms_core.c xms_a20.c xms_hma.c xms_emb.c xms_umb.c ext_mem.c mm_provider.c ck_io.c gxfer.c board.c jit.c xms_board_move.c test_xms_8086.c
"$T15"
rm -f "$T15"

echo
echo "### XMS 3.0 super-functions (88h/89h/8Eh/8Fh) test ###"
T16="$(mktemp -t rampage_xmssuper_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$T16" \
    xms_core.c xms_a20.c xms_hma.c xms_emb.c xms_umb.c ext_mem.c mm_provider.c ck_io.c gxfer.c board.c jit.c xms_board_move.c test_xms_super.c
"$T16"
rm -f "$T16"

echo
echo "### XMS tier-0 (8086) tailored build conformance (#77) ###"
T17="$(mktemp -t rampage_tier0_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -DXMM_TIER=0 -o "$T17" \
    xms_core.c xms_a20.c xms_umb.c mm_provider.c ck_io.c test_xms_tier0.c
"$T17"
rm -f "$T17"

echo
echo "### XMS tier-1 (286) build: dispatcher integration sans super-fns (#77) ###"
T18="$(mktemp -t rampage_tier1_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -DXMM_TIER=1 -o "$T18" \
    xms_core.c xms_a20.c xms_hma.c xms_emb.c xms_umb.c ext_mem.c mm_provider.c ck_io.c gxfer.c board.c jit.c xms_board_move.c test_xms_core.c
"$T18"
rm -f "$T18"

echo
echo "### UMB UMA-discovery glue (syntax check) ###"
"$CC" -Wall -Wextra -std=c89 -fsyntax-only xms_umb_uma.c && echo "xms_umb_uma.c: OK"

echo
echo "### XDMABUF DMA allocator test ###"
T11="$(mktemp -t rampage_dma_test.XXXXXX)"
trap 'rm -f "$T1" "$T2" "$T3" "$T4" "$T5" "$T6" "$T7" "$T8" "$T9" "$T10" "$T11"' EXIT
"$CC" -Wall -Wextra -std=c89 -o "$T11" \
    dma_alloc.c test_dma.c
"$T11"

echo
echo "### 286 LOADALL buffer construction test ###"
T12="$(mktemp -t rampage_loadall_test.XXXXXX)"
trap 'rm -f "$T1" "$T2" "$T3" "$T4" "$T5" "$T6" "$T7" "$T8" "$T9" "$T10" "$T11" "$T12"' EXIT
"$CC" -Wall -Wextra -std=c89 -o "$T12" \
    xms_loadall.c test_loadall.c
"$T12"

echo
echo "### LOADALL executor (NASM assemble check) ###"
if command -v nasm >/dev/null 2>&1; then
    nasm -f obj loadall.asm -o /tmp/rampage_loadall.obj && echo "loadall.asm: assembles OK"
    rm -f /tmp/rampage_loadall.obj
else
    echo "loadall.asm: skipped (nasm not on PATH)"
fi

echo
echo "### g_xfer transfer substrate test ###"
T13="$(mktemp -t rampage_gxfer_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$T13" gxfer.c test_gxfer.c
"$T13"
rm -f "$T13"

echo
echo "### unreal mover (NASM assemble check) ###"
if command -v nasm >/dev/null 2>&1; then
    nasm -f obj unreal.asm -o /tmp/rampage_unreal.obj && echo "unreal.asm: assembles OK"
    rm -f /tmp/rampage_unreal.obj
else
    echo "unreal.asm: skipped (nasm not on PATH)"
fi

echo
echo "### DMA xmem/xpkt primitives (over g_xfer) test ###"
T14="$(mktemp -t rampage_xmem_test.XXXXXX)"
"$CC" -Wall -Wextra -std=c89 -o "$T14" gxfer.c xmem.c test_xmem.c
"$T14"
rm -f "$T14"
