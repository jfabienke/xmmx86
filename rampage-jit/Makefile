# ========================================================================
# Makefile - Open Watcom wmake build for the RAMpage 286 JIT driver
#
#   wmake            build test.exe (DOS 16-bit real-mode harness)
#   wmake clean      remove build artifacts
#
# Requires: Open Watcom C (wcc, wlink) + NASM on PATH.
# For the hardware-execution path, add -DRUN_ON_HARDWARE to CFLAGS.
# ========================================================================

CC     = wcc
AS     = nasm
LINK   = wlink

# -ms small model, -0 8086 codegen, -s no stack checks, -zq quiet
# (-os measured net +7B on the resident engine -- default codegen is already size-tight)
CFLAGS = -ms -0 -s -zq

all : test.exe bench.exe provtest.exe ckdetect.exe mmprobe.exe umascan.exe umafill.exe shadtest.exe boardmap.exe xmscheck.exe mmtsr.com .SYMBOLIC

boardmap.exe : boardmap.obj board.obj jit.obj driver.obj
	$(LINK) name boardmap.exe system dos file boardmap.obj file board.obj file jit.obj file driver.obj

boardmap.obj : boardmap.c board.h rampage.h
	$(CC) $(CFLAGS) -fo=boardmap.obj boardmap.c

# ---- XMMx86 (XMS for 286) engine + on-86Box validation harness ----
xmscheck.exe : xmscheck.obj xms_core.obj xms_a20.obj xms_hma.obj xms_emb.obj xms_umb.obj xms_umb_uma.obj ext_mem.obj xms_loadall.obj loadall.obj ckcpu.obj ckhigh.obj gxfer.obj unreal.obj dma_alloc.obj mm_provider.obj mm_adapt_chipset.obj ck286.obj ck_io.obj umamap.obj uma_io.obj
	$(LINK) name xmscheck.exe system dos op quiet file xmscheck.obj,xms_core.obj,xms_a20.obj,xms_hma.obj,xms_emb.obj,xms_umb.obj,xms_umb_uma.obj,ext_mem.obj,xms_loadall.obj,loadall.obj,ckcpu.obj,ckhigh.obj,gxfer.obj,unreal.obj,dma_alloc.obj,mm_provider.obj,mm_adapt_chipset.obj,ck286.obj,ck_io.obj,umamap.obj,uma_io.obj

xmscheck.obj : xmscheck.c xms.h xms_loadall.h ext_mem.h
	$(CC) $(CFLAGS) -fo=xmscheck.obj xmscheck.c
xms_core.obj : xms_core.c xms.h ext_mem.h mm_provider.h
	$(CC) $(CFLAGS) -fo=xms_core.obj xms_core.c
xms_a20.obj : xms_a20.c xms.h mm_provider.h ck_hal.h
	$(CC) $(CFLAGS) -fo=xms_a20.obj xms_a20.c
xms_hma.obj : xms_hma.c xms.h
	$(CC) $(CFLAGS) -fo=xms_hma.obj xms_hma.c
xms_emb.obj : xms_emb.c xms.h
	$(CC) $(CFLAGS) -fo=xms_emb.obj xms_emb.c
xms_umb.obj : xms_umb.c xms.h
	$(CC) $(CFLAGS) -fo=xms_umb.obj xms_umb.c
xms_umb_uma.obj : xms_umb_uma.c xms.h umamap.h mm_provider.h
	$(CC) $(CFLAGS) -fo=xms_umb_uma.obj xms_umb_uma.c
ext_mem.obj : ext_mem.c ext_mem.h mm_provider.h
	$(CC) $(CFLAGS) -fo=ext_mem.obj ext_mem.c
xms_loadall.obj : xms_loadall.c xms_loadall.h
	$(CC) $(CFLAGS) -fo=xms_loadall.obj xms_loadall.c
dma_alloc.obj : dma_alloc.c dma.h
	$(CC) $(CFLAGS) -fo=dma_alloc.obj dma_alloc.c
loadall.obj : loadall.asm
	$(AS) -f obj loadall.asm -o loadall.obj
ckcpu.obj : ckcpu.asm
	$(AS) -f obj ckcpu.asm -o ckcpu.obj
ckhigh.obj : ckhigh.asm
	$(AS) -f obj ckhigh.asm -o ckhigh.obj

mmtsr.com : mmtsr.asm
	$(AS) -f bin mmtsr.asm -o mmtsr.com

umafill.exe : umafill.obj umamap.obj uma_io.obj mm_provider.obj mm_adapt_chipset.obj ck286.obj ck_io.obj
	$(LINK) name umafill.exe system dos file umafill.obj file umamap.obj file uma_io.obj file mm_provider.obj file mm_adapt_chipset.obj file ck286.obj file ck_io.obj

umafill.obj : umafill.c umamap.h mm_provider.h
	$(CC) $(CFLAGS) -fo=umafill.obj umafill.c

shadtest.exe : shadtest.obj umamap.obj uma_io.obj mm_provider.obj mm_adapt_chipset.obj ck286.obj ck_io.obj
	$(LINK) name shadtest.exe system dos file shadtest.obj file umamap.obj file uma_io.obj file mm_provider.obj file mm_adapt_chipset.obj file ck286.obj file ck_io.obj

shadtest.obj : shadtest.c umamap.h mm_provider.h
	$(CC) $(CFLAGS) -fo=shadtest.obj shadtest.c

test.exe : main.obj jit.obj driver.obj
	$(LINK) name test.exe system dos file main.obj file jit.obj file driver.obj

bench.exe : bench.obj jit.obj driver.obj
	$(LINK) name bench.exe system dos file bench.obj file jit.obj file driver.obj

provtest.exe : test_provider.obj mm_provider.obj mm_adapt_board.obj board.obj jit.obj driver.obj
	$(LINK) name provtest.exe system dos file test_provider.obj file mm_provider.obj file mm_adapt_board.obj file board.obj file jit.obj file driver.obj

main.obj : main.c rampage.h
	$(CC) $(CFLAGS) -fo=main.obj main.c

bench.obj : bench.c rampage.h
	$(CC) $(CFLAGS) -fo=bench.obj bench.c

test_provider.obj : test_provider.c mm_provider.h board.h rampage.h
	$(CC) $(CFLAGS) -fo=test_provider.obj test_provider.c

mm_provider.obj : mm_provider.c mm_provider.h
	$(CC) $(CFLAGS) -fo=mm_provider.obj mm_provider.c

mm_adapt_board.obj : mm_adapt_board.c mm_provider.h board.h rampage.h
	$(CC) $(CFLAGS) -fo=mm_adapt_board.obj mm_adapt_board.c

board.obj : board.c board.h rampage.h
	$(CC) $(CFLAGS) -fo=board.obj board.c

ckdetect.exe : ckdetect.obj ck286.obj ck_io.obj
	$(LINK) name ckdetect.exe system dos file ckdetect.obj file ck286.obj file ck_io.obj

ckdetect.obj : ckdetect.c ck_hal.h
	$(CC) $(CFLAGS) -fo=ckdetect.obj ckdetect.c

ck286.obj : ck286.c ck_hal.h
	$(CC) $(CFLAGS) -fo=ck286.obj ck286.c

ck_io.obj : ck_io.c ck_hal.h
	$(CC) $(CFLAGS) -fo=ck_io.obj ck_io.c

mmprobe.exe : mmprobe.obj mm_adapt_chipset.obj mm_provider.obj ck286.obj ck_io.obj
	$(LINK) name mmprobe.exe system dos file mmprobe.obj file mm_adapt_chipset.obj file mm_provider.obj file ck286.obj file ck_io.obj

mmprobe.obj : mmprobe.c mm_provider.h
	$(CC) $(CFLAGS) -fo=mmprobe.obj mmprobe.c

mm_adapt_chipset.obj : mm_adapt_chipset.c mm_provider.h ck_hal.h
	$(CC) $(CFLAGS) -fo=mm_adapt_chipset.obj mm_adapt_chipset.c

umascan.exe : umascan.obj umamap.obj uma_io.obj
	$(LINK) name umascan.exe system dos file umascan.obj file umamap.obj file uma_io.obj

umascan.obj : umascan.c umamap.h
	$(CC) $(CFLAGS) -fo=umascan.obj umascan.c

umamap.obj : umamap.c umamap.h
	$(CC) $(CFLAGS) -fo=umamap.obj umamap.c

uma_io.obj : uma_io.c umamap.h
	$(CC) $(CFLAGS) -fo=uma_io.obj uma_io.c

jit.obj : jit.c rampage.h
	$(CC) $(CFLAGS) -fo=jit.obj jit.c

driver.obj : driver.asm
	$(AS) -f obj driver.asm -o driver.obj

# ---- XMMX86.SYS resident device driver + INT 2Fh client validator ----
# Built as a single-segment raw binary (one DGROUP => CS=DS=DGROUP, device
# header at offset 0). Copydown split (#66): the explicit ORDER places the
# init-only _ITEXT class AFTER _BSS, so the driver reports its resident end at
# init_base and DOS reclaims _ITEXT; ordering _ITEXT last also makes wlink emit
# _BSS into the image as zeros. Validated on 86Box: loads, detected via INT 2Fh
# 4300h (AL=80h), serves XMS through the entry point, and the resident image
# excludes the discarded init code.
xmmx86.sys : xmmx86.obj xms_core.obj xms_a20.obj xms_hma.obj xms_emb.obj xms_umb.obj ext_mem.obj gxfer.obj xms_loadall.obj loadall.obj ckcpu.obj unreal.obj mm_provider.obj ck_io.obj
	$(LINK) op quiet ORDER CLNAME CODE CLNAME DATA CLNAME BSS CLNAME ITEXT format raw bin name xmmx86.sys libpath $(%WATCOM)/lib286/dos library clibs file xmmx86.obj,xms_core.obj,xms_a20.obj,xms_hma.obj,xms_emb.obj,xms_umb.obj,ext_mem.obj,gxfer.obj,xms_loadall.obj,loadall.obj,ckcpu.obj,unreal.obj,mm_provider.obj,ck_io.obj

xmmx86.obj : xmmx86.asm
	$(AS) -f obj xmmx86.asm -o xmmx86.obj

# ---- LIM EMS provider (tier-0 only). The integrated driver is built via
# ---- `EMS=1 ./build_loadhigh.sh` (adds these to the tier-0 blob, -dEMS the
# ---- tier-0 engine + stub); that script is authoritative for the EMS link set.
# ---- These rules give wmake parity for the C/asm objects. NB the conv copy
# ---- primitive is the nasm ems_conv_asm.obj: ems_conv.c is host-only (its
# ---- target branch compiles to no code under Watcom), so it is not built here.
ems_core.obj : ems_core.c ems.h
	$(CC) $(CFLAGS) -fo=ems_core.obj ems_core.c
ems_move.obj : ems_move.c ems.h
	$(CC) $(CFLAGS) -fo=ems_move.obj ems_move.c
ems_conv_asm.obj : ems_conv_asm.asm
	$(AS) -f obj ems_conv_asm.asm -o ems_conv_asm.obj
ems_board.obj : ems_board.c ems.h ems_board.h board.h rampage.h
	$(CC) $(CFLAGS) -fo=ems_board.obj ems_board.c
ems_provider.obj : ems_provider.c ems.h ems_board.h board.h
	$(CC) $(CFLAGS) -fo=ems_provider.obj ems_provider.c
ems67.obj : ems67.asm
	$(AS) -f obj -dXMM_TIER=0 ems67.asm -o ems67.obj
board_detect.obj : board_detect.c board.h ck_hal.h
	$(CC) $(CFLAGS) -fo=board_detect.obj board_detect.c

xmsload.exe : xmsload.obj xmscli.obj
	$(LINK) name xmsload.exe system dos op quiet file xmsload.obj,xmscli.obj

xmsload.obj : xmsload.c xms.h
	$(CC) $(CFLAGS) -fo=xmsload.obj xmsload.c

xmscli.obj : xmscli.asm
	$(AS) -f obj xmscli.asm -o xmscli.obj

# ---- g_xfer: CPU-dispatched transfer substrate (286 LOADALL / 386 unreal) ----
gxfer.obj : gxfer.c gxfer.h xms_loadall.h
	$(CC) $(CFLAGS) -fo=gxfer.obj gxfer.c

unreal.obj : unreal.asm
	$(AS) -f obj unreal.asm -o unreal.obj

xmem.obj : xmem.c dma.h gxfer.h
	$(CC) $(CFLAGS) -fo=xmem.obj xmem.c

clean : .SYMBOLIC
	-del *.obj
	-del test.exe
