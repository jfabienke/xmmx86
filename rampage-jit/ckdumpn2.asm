;============================================================================
; ckdump.asm - dump C&T SCAT/NEAT chipset registers via the 0x22/0x23
; index/data port pair, so we can RE the LIVE chipset state instead of
; assuming it. Prints "40=XX 48=XX 4A=XX 4B=XX 4C=XX 4D=XX 4F=XX" to stdout.
;   0x40 version (SCAT: 01/04 plain, 13 sx) · 0x48 ROM-enable · 0x4A/4B/4C
;   shadow-enable · 0x4D DRAM config (low nibble >=4 gates shadow) · 0x4F EMS.
; Build: nasm -f bin ckdump.asm -o ckdump.com
;============================================================================
        cpu 8086
        bits 16
        org 0x100
start:
        mov     si, indices
        mov     di, outbuf
.loop:
        mov     al, [cs:si]
        cmp     al, 0FFh
        je      .print
        ; label: two hex chars of the index
        call    hex8_di
        mov     byte [cs:di], '='
        inc     di
        ; read the register: OUT 22h,index ; IN AL,23h
        mov     al, [cs:si]
        cli
        out     022h, al
        in      al, 023h
        sti
        call    hex8_di
        mov     byte [cs:di], ' '
        inc     di
        inc     si
        jmp     .loop
.print:
        mov     byte [cs:di], 0Dh
        mov     byte [cs:di+1], 0Ah
        mov     byte [cs:di+2], '$'
        mov     ah, 09h
        mov     dx, outbuf
        int     21h
        mov     ax, 4C00h
        int     21h

; AL -> 2 hex chars at [cs:di], di += 2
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

indices  db 065h,066h,067h,068h,069h,06Ah,06Bh,06Ch,06Dh,0FFh
outbuf   times 64 db 0
