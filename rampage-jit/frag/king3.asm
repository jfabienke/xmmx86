; king3.asm - Kingston/C&T 82C631 three-write primitive TEMPLATE (18 bytes)
;
; The KTM-16AT map primitive disassembled from KTCEMM.SYS @1744h: select the
; logical map register at base+2, then the two physical-page bytes on the
; consecutive ports (INC DX walks base+2 -> +3 -> +4). Serves the map role
; (sel = window&3Fh, lo = page&FF, hi = (page>>8)&83h per KTCEMM @1773) and
; the unmap role (lo = FFh, hi = 03h -- physical page 3FFh, the disabled-
; window sentinel KTCEMM keeps verbatim in board mode, @1759).
;
; IF-preserving, clobbers DX/AL, near RET. Sentinels: sel_port = 0xE3A7,
; sel = 0xD1, lo = 0xD2, hi = 0xD3.
        bits 16
        pushf
        cli
        mov     dx, 0xE3A7              ; slot: sel_port = base+2  (imm16)
        mov     al, 0xD1                ; slot: sel = window&3Fh   (imm8)
        out     dx, al
        inc     dx                      ; -> base+3
        mov     al, 0xD2                ; slot: lo = page bits 7..0 (imm8)
        out     dx, al
        inc     dx                      ; -> base+4
        mov     al, 0xD3                ; slot: hi = page bits 9..8 / ctrl (imm8)
        out     dx, al
        popf
        ret
