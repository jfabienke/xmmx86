; ast4.asm - AST RAMpage 286 four-write map primitive TEMPLATE (27 bytes)
;
; The byte-verified REMM.SYS v4.31 sequence (docs/HARDWARE_INTERFACE.md,
; legacy jit.c synthesize_map_page): window select at BASE|C000h, attribute
; at BASE|C001h (INC DX), 16-bit physical-page register at BASE (OUT DX,AX),
; commit/enable at BASE|4001h. Values: winsel = window<<2, pagereg =
; ((page&1FFh)<<2)|2, commit value fixed 1.
;
; IF-preserving, clobbers DX/AX, near RET. Sentinels: map_port = 0xE3A7,
; winsel = 0xD1, attr = 0xD2, base_port = 0xE4A8, pagereg = 0xE5A9,
; commit_port = 0xE6AA.
        bits 16
        pushf
        cli
        mov     dx, 0xE3A7              ; slot: map_port = base|C000h  (imm16)
        mov     al, 0xD1                ; slot: winsel = window<<2     (imm8)
        out     dx, al
        inc     dx                      ; -> base|C001h
        mov     al, 0xD2                ; slot: attr                   (imm8)
        out     dx, al
        mov     dx, 0xE4A8              ; slot: base_port              (imm16)
        mov     ax, 0xE5A9              ; slot: pagereg = (P<<2)|2     (imm16)
        out     dx, ax
        mov     dx, 0xE6AA              ; slot: commit_port = base|4001h (imm16)
        mov     al, 0x01                ; fixed: commit value
        out     dx, al
        popf
        ret
