;============================================================================
; hmapoc.asm - #67 proof-of-concept loader (.COM). Validates the init-time HMA
; relocation MECHANISM on real hardware: enable A20 (KBC), copy the 0xC000-based
; blob to 0xFFFF:0xC000, far-call it, and report whether it executed correctly
; from the HMA (AX==0x1234 and BX==0xC000). Result is written to A:\RESULT.TXT.
;
; Build: nasm -f bin hmapoc.asm -o hmapoc.com   (blob incbin'd; see Makefile)
;============================================================================
        bits 16
        cpu 286
        org 0x100

start:
        ; --- enable A20 via the 8042 keyboard controller (robust on 286) ---
        cli
        call    kbc_wait
        mov     al, 0xD1                ; 8042: write output port
        out     0x64, al
        call    kbc_wait
        mov     al, 0xDF                ; A20 on (bit1), keyboard enabled
        out     0x60, al
        call    kbc_wait
        sti

        ; --- copy the blob to 0xFFFF:0xC000 ---
        mov     si, blob
        mov     ax, 0xFFFF
        mov     es, ax
        mov     di, 0xC000
        mov     cx, blob_size
        cld
        rep     movsb

        ; --- far-call 0xFFFF:0xC000 (the relocated engine entry) ---
        mov     word [ent],   0xC000
        mov     word [ent+2], 0xFFFF
        call    far [ent]               ; -> AX=sum, BX=linked offset

        ; --- evaluate: AX must be 0x1234 and BX must be 0xC000 ---
        mov     dx, msg_fail
        cmp     ax, 0x1234
        jne     .report
        cmp     bx, 0xC000
        jne     .report
        mov     dx, msg_ok
.report:
        ; write DX (message) to A:\RESULT.TXT
        push    dx
        mov     ah, 0x3C                ; create file
        xor     cx, cx
        mov     dx, fname
        int     0x21
        jc      .exit
        mov     bx, ax                  ; handle
        pop     dx                      ; message ptr
        mov     si, dx
        mov     cx, 0
.len:   cmp     byte [si], '$'
        je      .haslen
        inc     si
        inc     cx
        jmp     .len
.haslen:
        mov     ah, 0x40                ; write CX bytes from DS:DX
        int     0x21
        mov     ah, 0x3E                ; close
        int     0x21
.exit:
        mov     ax, 0x4C00
        int     0x21

;--- wait for 8042 input buffer empty (port 64h bit 1 = 0) ---
kbc_wait:
        in      al, 0x64
        test    al, 2
        jnz     kbc_wait
        ret

fname    db 'RESULT.TXT', 0
msg_ok   db 'HMA exec OK: AX=1234 BX=C000 (engine ran from FFFF:C000)', 13, 10, '$'
msg_fail db 'HMA exec FAIL (AX/BX mismatch - 0xC000-based code did not run high)', 13, 10, '$'

ent      dd 0

blob:    incbin "hmablob.bin"
blob_end:
blob_size equ blob_end - blob
