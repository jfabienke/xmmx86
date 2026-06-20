;============================================================================
; ckhigh.asm - "am I running relocated high?" probe
;
;   int running_high(void)  -> 1 if CS >= 0xA000 (UMB/HMA-resident), else 0
;
; When the engine is relocated into the HMA (CS=0xFFFF), the CPU-native movers
; (286 LOADALL / 386 unreal) cannot run: they reload CS / toggle CR0.PE, which is
; incompatible with executing at CS=0xFFFF. The deferred fast-mover self-test
; (#64) checks this and stays on the INT 15h/87h mover when high. Linked into
; both the HMA engine blob and the standalone xmscheck (which runs low -> 0).
;============================================================================
        bits 16
        cpu 286
        segment _TEXT public class=CODE use16
        group DGROUP _TEXT
        global running_high_

running_high_:
        mov     ax, cs
        cmp     ax, 0A000h
        jb      .low
        mov     ax, 1
        ret
.low:
        xor     ax, ax
        ret
