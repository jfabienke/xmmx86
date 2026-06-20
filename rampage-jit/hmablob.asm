;============================================================================
; hmablob.asm - #67 proof-of-concept: a tiny "engine" linked to run at a fixed
; HMA offset (0xC000 in segment 0xFFFF). Built with
;   wlink ... ORDER CLNAME CODE OFFSET=0xC000 ... format raw bin
; so every absolute (CS-relative) reference is 0xC000-based. Copied verbatim to
; 0xFFFF:0xC000 and far-called there (A20 on), it must run correctly with NO
; runtime relocation -- this is exactly what the relocated XMM286 engine does.
;
; hma_entry is far-called; it reads its own 0xC000-based data and returns the
; sum in AX (expect 0x1234) and its own linked offset in BX (expect 0xC000).
;============================================================================
        bits 16
        cpu 286
        segment _TEXT public class=CODE use16
        group DGROUP _TEXT
        global hma_entry

hma_entry:
        mov     ax, [cs:hma_a]          ; absolute 0xC000-based data ref
        add     ax, [cs:hma_b]
        mov     bx, hma_entry           ; absolute offset load (expect 0xC000)
        retf

hma_a   dw 0x1200
hma_b   dw 0x0034
