;============================================================================
; xmsprobe.asm - tiny INT 2Fh XMS client that validates the RESIDENT driver
;                (not a linked-in engine). Emits to BOTH port 80h (86Box
;                postcard -> stderr [POST80]) and port 0xE9 (QEMU debugcon).
;
; Sequence emitted:
;   E1 <inst>                 install check (INT 2Fh 4300h -> AL; expect 80)
;   E2 <verLo> <verHi> <hma>  GetVersion (AH=00 -> AX=0300, DX bit0 = HMA exists)
;   E4 <lfLo> <lfHi> <totLo> <totHi>   QueryFree (AH=08 -> AX/DX KB)
;   EE                        done
;
; Build: nasm -f bin xmsprobe.asm -o xmsprobe.com
;============================================================================
        cpu 8086
        bits 16
        org 0x100

%macro EMIT 0                           ; AL -> port 80h (86Box) AND 0xE9 (QEMU)
        out     080h, al
        out     0E9h, al
%endmacro

start:
        mov     ax, 4300h               ; XMS install check
        int     2Fh
        mov     [cs:v_inst], al
        cmp     al, 80h
        jne     .emit

        mov     ax, 4310h               ; get the driver entry point -> ES:BX
        int     2Fh
        mov     [cs:entry], bx
        mov     [cs:entry+2], es

        xor     ah, ah                  ; fn 00h: Get Version
        call    far [cs:entry]
        mov     [cs:v_ver], ax
        mov     [cs:v_hma], dx

        mov     ah, 08h                 ; fn 08h: Query Free Extended Memory
        call    far [cs:entry]
        mov     [cs:v_lf], ax
        mov     [cs:v_tot], dx
        mov     byte [cs:v_ok], 1

.emit:
        mov     al, 0E1h
        EMIT
        mov     al, [cs:v_inst]
        EMIT                            ; expect 80
        cmp     byte [cs:v_ok], 0
        je      .done

        mov     al, 0E2h
        EMIT
        mov     ax, [cs:v_ver]
        EMIT                            ; ver lo (00)
        mov     al, ah
        EMIT                            ; ver hi (03)
        mov     al, [cs:v_hma]
        EMIT                            ; HMA exists (DL bit0)

        mov     al, 0E4h
        EMIT
        mov     ax, [cs:v_lf]
        EMIT                            ; largest free KB lo
        mov     al, ah
        EMIT                            ; largest free KB hi
        mov     ax, [cs:v_tot]
        EMIT                            ; total free KB lo
        mov     al, ah
        EMIT                            ; total free KB hi
.done:
        mov     al, 0EEh
        EMIT
        mov     ax, 4C00h
        int     21h

v_inst  db 0
v_ok    db 0
v_ver   dw 0
v_hma   dw 0
v_lf    dw 0
v_tot   dw 0
entry   dd 0
