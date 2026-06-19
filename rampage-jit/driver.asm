; ========================================================================
; driver.asm - Direct low-level hardware primitives for the AST RAMpage! 286
;
; Hand-written real-mode routines that talk to the mapping ASIC. Bound to C
; via the #pragma aux blocks in rampage.h (Open Watcom register convention,
; leading-underscore symbol names).
;
; Assemble: nasm -f obj driver.asm -o driver.obj
; ========================================================================

bits 16

section _TEXT class=CODE public

global _verify_uma_target_active
global _execute_nasm_unmap

;-------------------------------------------------------------------------
; _verify_uma_target_active(window_idx, base_port, attr)
;   Watcom register map (rampage.h #pragma aux):
;     AX = window_idx (0..63)
;     DX = base_port  (e.g. 0x0218)
;     BX = attribute byte (in BL)
;   Returns: AX = 1 if the window reads back active/mapped, else AX = 0.
;
;   Reproduces REMM's proven status sequence: write attribute to BASE|0xC001,
;   write window-select to BASE|0xC000, then read status from the raw BASE
;   port and test the active bit.  modify [ax dx]; BX/CX/SI/DI/BP preserved.
;-------------------------------------------------------------------------
_verify_uma_target_active:
    push    ax                      ; stash raw window index

    mov     ax, dx                  ; AX = base_port
    or      ax, 0xC000              ; AX = BASE | 0xC000 (mapping bank)

    ; 1. attribute -> BASE|0xC001
    mov     dx, ax
    inc     dx                      ; DX = BASE | 0xC001
    mov     al, bl                  ; AL = attribute byte
    out     dx, al

    ; 2. window select -> BASE|0xC000
    dec     dx                      ; DX = BASE | 0xC000
    pop     ax                      ; AX = window_idx
    shl     al, 1
    shl     al, 1                   ; AL = window_idx << 2
    out     dx, al

    ; 3. status read-back from raw BASE
    and     dx, 0x3FFF              ; strip high-nibble bank bits -> BASE
    in      al, dx
    test    al, 0x02                ; bit 1 = active/mapped (newer boards)
    jz      .failed

    mov     ax, 1                   ; SUCCESS
    ret

.failed:
    xor     ax, ax                  ; FAULT
    ret

;-------------------------------------------------------------------------
; _execute_nasm_unmap(base_port)
;   Watcom register map: DX = base_port.  Clears mappings / disables the
;   bank-switched address decode on the board.  Preserves caller IF.
;-------------------------------------------------------------------------
_execute_nasm_unmap:
    pushf
    cli
    or      dx, 0x8000              ; control bank (BASE|0x8000)
    mov     al, 0x40                ; clear / disable
    out     dx, al
    inc     dx                      ; BASE|0x8001
    xor     al, al
    out     dx, al                  ; latch the clear
    popf
    ret
