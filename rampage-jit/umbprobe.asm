;============================================================================
; umbprobe.asm - report the largest available UMB from the RESIDENT XMS driver.
;   XMS fn 10h (Allocate UMB) with DX=0xFFFF paragraphs is the standard "query
;   largest" idiom: the driver fails with BL=0xB0 and returns DX = the largest
;   UMB size it can offer (in paragraphs). On a bare SCAT machine the default
;   driver has no UMBs (open-bus UMA) -> DX=0; with the chipset shadow-RAM
;   provisioner the UMA becomes writable RAM -> DX = the provisioned pool.
;   Prints "UMB=XXXX ERR=YY" (hex paragraphs / XMS error) to stdout so a
;   `UMBPROBE.COM > RESULT.TXT` redirect captures it on the write-through floppy.
; Build: nasm -f bin umbprobe.asm -o umbprobe.com
;============================================================================
        cpu 8086
        bits 16
        org 0x100
start:
        mov     ax, 4300h               ; XMS install check
        int     2Fh
        cmp     al, 80h
        jne     no_xms
        mov     ax, 4310h               ; driver entry -> ES:BX
        int     2Fh
        mov     [cs:entry], bx
        mov     [cs:entry+2], es

        mov     ah, 10h                 ; fn 10h: Allocate UMB
        mov     dx, 0FFFFh              ; request max -> query largest available
        call    far [cs:entry]          ; AX=0 fail (BL=err, DX=largest), AX=1 ok (DX=granted)

        mov     di, umbhex
        push    ax
        mov     ax, dx                  ; DX = largest/granted paragraphs
        call    hex16
        pop     ax
        mov     di, errhex
        mov     al, bl                  ; BL = XMS error code
        call    hex8
        mov     ah, 09h
        mov     dx, msg
        int     21h
        jmp     done
no_xms:
        mov     ah, 09h
        mov     dx, noxmsmsg
        int     21h
done:
        mov     ax, 4C00h
        int     21h

; AX -> 4 hex chars at [cs:di]
hex16:
        push    ax
        mov     al, ah
        call    hex8
        pop     ax
        call    hex8
        ret
; AL -> 2 hex chars at [cs:di]
hex8:
        push    ax
        push    cx
        mov     ah, al
        mov     cl, 4
        shr     al, cl
        call    nyb
        mov     al, ah
        and     al, 0Fh
        call    nyb
        pop     cx
        pop     ax
        ret
nyb:
        and     al, 0Fh
        add     al, '0'
        cmp     al, '9'
        jbe     .st
        add     al, 7
.st:
        mov     [cs:di], al
        inc     di
        ret

msg      db 'UMB='
umbhex   db '0000 ERR='
errhex   db '00', 0Dh, 0Ah, '$'
noxmsmsg db 'NO-XMS', 0Dh, 0Ah, '$'
entry    dd 0
