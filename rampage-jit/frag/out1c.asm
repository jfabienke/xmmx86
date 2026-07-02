; out1c.asm - single-OUT + per-map commit TEMPLATE (16 bytes)
;
; The consecutive family with COMMIT_PER_MAP (AST-style latch on a clone):
; bank OUT, then commit_port <- 1 so the latch takes effect. Serves both the
; map role (val = page+bias) and the unmap role (val = unmap_value; the
; commit re-issue makes the disable take effect -- board.c:369-375 legacy).
;
; IF-preserving, clobbers DX/AL, near RET. Sentinels: port = 0xE3A7,
; val = 0xD1, commit_port = 0xE4A8. The commit VALUE (1) is fixed in the
; template, not a slot.
        bits 16
        pushf
        cli
        mov     dx, 0xE3A7              ; slot: port         (imm16)
        mov     al, 0xD1                ; slot: val          (imm8)
        out     dx, al
        mov     dx, 0xE4A8              ; slot: commit_port  (imm16)
        mov     al, 0x01                ; fixed: commit value
        out     dx, al
        popf
        ret
