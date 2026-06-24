;============================================================================
; ckcpu.asm - CPU-generation probe (split out of loadall.asm, #77)
;
;   int ck_cpu_type(void)  -> 0 = 8086/88, 2 = 80286, 3 = 80386+
;
; FLAGS bits 12-15 behaviour: stuck high = 8086/88, stuck low = 286, writable
; = 386+. gxfer's CPU dispatch needs this on BOTH the 286 (LOADALL) and the 386
; (unreal) tiers, so it lives apart from the tier-1-only LOADALL mover in
; loadall.asm -- the 386/unreal blob carries CPU detection but NOT the LOADALL
; executor.
;
; Build: nasm -f obj ckcpu.asm -o ckcpu.obj    (Open Watcom small model)
;============================================================================
        bits 16

        section _TEXT public align=16 class=CODE

        global  _ck_cpu_type

;----------------------------------------------------------------------------
; int ck_cpu_type(void) -> AX   (FLAGS bits 12-15 behaviour)
;----------------------------------------------------------------------------
_ck_cpu_type:
        pushf
        xor     ax, ax
        push    ax
        popf                            ; try to clear FLAGS bits 12-15
        pushf
        pop     ax
        and     ax, 0F000h
        cmp     ax, 0F000h
        je      .c8086                  ; stuck high -> 8086/88
        mov     ax, 0F000h
        push    ax
        popf                            ; try to set bits 12-15
        pushf
        pop     ax
        and     ax, 0F000h
        jz      .c286                   ; stuck low -> 80286
        mov     ax, 3
        jmp     .cdone
.c286:  mov     ax, 2
        jmp     .cdone
.c8086: xor     ax, ax
.cdone: popf
        ret
