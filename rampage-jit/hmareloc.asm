;============================================================================
; hmareloc.asm - #67 execution de-risk: runtime-relocate the engine to an
; arbitrary HMA offset (via the reloc table) and prove it serves XMS there.
;
; The engine blob (xmmeng_c000.bin) was built at base 0xC000. Here we copy it to
; 0xFFFF:0xD400 (a DIFFERENT offset, simulating a runtime DOS-slack address),
; patch the 367 reloc-table words by +0x1400, enable A20, and far-call it. The
; engine lazy-inits (post-boot, safe) and answers Get Version + Query Free from
; 0xFFFF:0xD400. If the values are right, runtime relocation works end to end.
;
; Build: nasm -f bin hmareloc.asm -o hmareloc.com  (incbin engine + reloc table)
;============================================================================
        bits 16
        cpu 286
        org 0x100

SRC_BASE  equ 0C000h            ; engine was linked at OFFSET=0xC000
DEST_OFF  equ 0D400h            ; runtime target offset in segment 0xFFFF
DELTA     equ DEST_OFF - SRC_BASE      ; 0x1400

start:
        ; --- enable A20 (8042 KBC) ---
        cli
        call    kbc_wait
        mov     al, 0D1h
        out     64h, al
        call    kbc_wait
        mov     al, 0DFh
        out     60h, al
        call    kbc_wait
        sti

        ; --- copy engine blob -> 0xFFFF:DEST_OFF ---
        mov     si, blob
        mov     ax, 0FFFFh
        mov     es, ax
        mov     di, DEST_OFF
        mov     cx, blob_size
        cld
        rep     movsb

        ; --- patch reloc table: word at FFFF:(DEST_OFF + off) += DELTA ---
        mov     si, reloc
        mov     cx, reloc_count
.patch:
        mov     bx, [si]
        add     bx, DEST_OFF
        add     word [es:bx], DELTA
        add     si, 2
        loop    .patch

        ; --- Get Version (AH=00) on the relocated engine ---
        mov     word [callptr],   DEST_OFF
        mov     word [callptr+2], 0FFFFh
        xor     ax, ax
        call    far [callptr]
        mov     [r_ver], ax
        mov     [r_dx],  dx

        ; --- Query Free (AH=08) ---
        mov     word [callptr],   DEST_OFF
        mov     word [callptr+2], 0FFFFh
        mov     ax, 0800h
        call    far [callptr]
        mov     [r_free], ax

        ; --- format result line ---
        mov     ax, [r_ver]
        mov     di, h_ver
        call    word2hex
        mov     ax, [r_dx]
        mov     di, h_dx
        call    word2hex
        mov     ax, [r_free]
        mov     di, h_free
        call    word2hex
        ; verdict: ver==0x0300 && (dx&1) && free>0
        mov     dx, msg_fail
        mov     ax, [r_ver]
        cmp     ax, 0300h
        jne     .verdict
        test    word [r_dx], 1
        jz      .verdict
        cmp     word [r_free], 0
        je      .verdict
        mov     dx, msg_ok
.verdict:
        mov     [verdict_p], dx

        ; --- write RESULT.TXT ---
        mov     ah, 3Ch
        xor     cx, cx
        mov     dx, fname
        int     21h
        jc      .exit
        mov     bx, ax
        ; write verdict line
        mov     dx, [verdict_p]
        call    strlen
        mov     ah, 40h
        int     21h
        ; write detail line
        mov     dx, detail
        mov     cx, detail_len
        mov     ah, 40h
        int     21h
        mov     ah, 3Eh
        int     21h
.exit:
        mov     ax, 4C00h
        int     21h

;--- CX = length of $-terminated string at DS:DX ---
strlen:
        push    si
        mov     si, dx
        xor     cx, cx
.sl:    cmp     byte [si], '$'
        je      .sd
        inc     si
        inc     cx
        jmp     .sl
.sd:    pop     si
        ret

;--- AX -> 4 hex chars at DS:DI ---
word2hex:
        mov     cx, 4
.wh:    rol     ax, 4
        mov     bl, al
        and     bl, 0Fh
        cmp     bl, 10
        jb      .d
        add     bl, 'A' - 10
        jmp     .p
.d:     add     bl, '0'
.p:     mov     [di], bl
        inc     di
        loop    .wh
        ret

kbc_wait:
        in      al, 64h
        test    al, 2
        jnz     kbc_wait
        ret

fname     db 'RESULT.TXT', 0
msg_ok    db 'RELOC OK: engine serves XMS from FFFF:D400', 13,10, '$'
msg_fail  db 'RELOC FAIL: relocated engine did not answer correctly', 13,10, '$'
detail    db 'ver='
h_ver     db '????'
          db ' dxflags='
h_dx      db '????'
          db ' freeKB='
h_free    db '????'
          db 13,10
detail_len equ $ - detail

verdict_p dw 0
callptr   dd 0
r_ver     dw 0
r_dx      dw 0
r_free    dw 0

        align 2
blob:   incbin "xmmeng_c000.bin"
blob_end:
blob_size equ blob_end - blob

        align 2
reloc:  incbin "reloc.bin"
reloc_end:
reloc_count equ (reloc_end - reloc) / 2
