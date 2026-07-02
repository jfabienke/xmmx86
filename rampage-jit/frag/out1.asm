; out1.asm - single-OUT board primitive TEMPLATE (10 bytes)
;
; Serves three roles (tools/mkfrag.py ROLES): consecutive-family map
; (port = io_base+window, val = page+bias), high-offset-family map
; (port = io_base|(window<<14), val = page|attr), and the single-OUT unmap
; for both families (val = unmap_value). The role's value-ids compute the
; slot values at synthesis time (board.c frag_synthesize).
;
; Contract (identical to the legacy synth_consecutive/synth_high_offset):
; IF-preserving (PUSHF/CLI ... POPF), clobbers DX/AL, near RET. Sentinels:
; port = 0xE3A7 (imm16), val = 0xD1 (imm8) -- declared in mkfrag.py FRAGS.
        bits 16
        pushf
        cli
        mov     dx, 0xE3A7              ; slot: port  (imm16)
        mov     al, 0xD1                ; slot: val   (imm8)
        out     dx, al
        popf
        ret
