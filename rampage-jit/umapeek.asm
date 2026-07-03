;============================================================================
; umapeek.asm - probe each 16K UMA block C0000-EFFFF exactly as uma_scan does:
;   read byte 0 (rd), write 0xAA/read-back, write 0x55/read-back (writable?),
;   restore. Prints "<seghi>:<rd><W|->" per block so we can see why uma_scan
;   found no UMA_EMPTY (open bus = rd FF + not writable).
; Build: nasm -f bin umapeek.asm -o umapeek.com
;============================================================================
        cpu 8086
        bits 16
        org 0x100
start:
        mov     di, outbuf
        mov     bx, 0C000h              ; first block segment
.blk:
        cmp     bx, 0F000h
        jae     .print
        push    es
        mov     es, bx
        xor     si, si
        mov     dl, [es:si]             ; rd = original byte 0
        ; writable test: write AA, read; write 55, read; restore
        mov     byte [es:si], 0AAh
        mov     al, [es:si]
        mov     cl, al                  ; cl = readback1
        mov     byte [es:si], 055h
        mov     al, [es:si]             ; al = readback2
        mov     [es:si], dl             ; restore
        pop     es
        ; label: seg high byte (e.g. C0, C4, D0...)
        mov     al, bh
        call    hex8_di
        mov     byte [cs:di], ':'
        inc     di
        mov     al, dl                  ; rd
        call    hex8_di
        ; writable if cl==AA && al==55
        mov     ah, 'W'
        cmp     cl, 0AAh
        jne     .notw
        cmp     al, 055h
        je      .wok
.notw:  mov     ah, '-'
.wok:   mov     [cs:di], ah
        inc     di
        mov     byte [cs:di], ' '
        inc     di
        add     bx, 0400h               ; next 16K block
        jmp     .blk
.print:
        mov     word [cs:di], 0A0Dh
        mov     byte [cs:di+2], '$'
        mov     ah, 09h
        mov     dx, outbuf
        int     21h
        mov     ax, 4C00h
        int     21h

hex8_di:
        push    ax
        push    cx
        mov     ah, al
        mov     cl, 4
        shr     al, cl
        call    .nyb
        mov     al, ah
        and     al, 0Fh
        call    .nyb
        pop     cx
        pop     ax
        ret
.nyb:
        and     al, 0Fh
        add     al, '0'
        cmp     al, '9'
        jbe     .st
        add     al, 7
.st:
        mov     [cs:di], al
        inc     di
        ret

outbuf  times 160 db 0
