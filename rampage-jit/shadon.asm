;============================================================================
; shadon.asm - standalone: shadow-enable C0000-DFFFF (0x4B=FF) + E0000-EFFFF
; (0x4C=0F) via SCAT ports 0x22/0x23, exactly as scat_shadow_set(RW) does its
; ENABLE writes, then exit. Pair with umapeek to see if 86Box makes a shadow-
; enabled block genuinely R/W (independent of the driver). Also clears ROM-enable
; (0x48) for C-D and write-protect (0x49) so nothing gates the write.
; Build: nasm -f bin shadon.asm -o shadon.com
;============================================================================
        cpu 8086
        bits 16
        org 0x100
start:
        cli
        ; 0x48 ROM-enable: clear C-D bits (keep E/F BIOS = 0xC0)
        mov     al, 048h
        out     022h, al
        mov     al, 0C0h
        out     023h, al
        ; 0x49 write-protect: clear all
        mov     al, 049h
        out     022h, al
        xor     al, al
        out     023h, al
        ; 0x4B shadow-enable C0000-DFFFF = all 8 blocks
        mov     al, 04Bh
        out     022h, al
        mov     al, 0FFh
        out     023h, al
        ; 0x4C shadow-enable E0000-EFFFF = low 4 (skip F BIOS)
        mov     al, 04Ch
        out     022h, al
        mov     al, 00Fh
        out     023h, al
        sti
        mov     ah, 09h
        mov     dx, msg
        int     21h
        mov     ax, 4C00h
        int     21h
msg     db 'SHADOW-ON',0Dh,0Ah,'$'
