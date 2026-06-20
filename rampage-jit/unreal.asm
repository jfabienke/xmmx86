;============================================================================
; unreal.asm - 386+ unreal-mode block mover (g_xfer 386 backend)
;
;   int g_xfer_unreal(const gxfer_op_t near *op)   ; op = { dd dst, dd src, dd len }
;
; Briefly enters protected mode (a plain CR0.PE toggle -- no KBC reset, unlike
; the 286), loads DS/ES with a flat 4 GB-limit data descriptor, returns to real
; mode WITHOUT reloading them so the hidden 4 GB limit persists ("unreal mode"),
; then `a32 rep movsd` copies between 32-bit linear addresses (DS/ES base 0).
; A20 must already be enabled for >1 MB (the A20 manager guarantees it).
;
; Validated on a 386-class CPU (QEMU i386) through the full g_xfer dispatch: a
; conventional<->extended round trip is byte-verified, with DOS continuing
; normally after the unreal->real transition (xmscheck, gated behind UNREAL.GO).
; The host-tested g_xfer model + the flat-GDT byte builder (gxfer.c) are the
; companion verified spec.
;
; Build: nasm -f obj unreal.asm   (Open Watcom small model; watcall: op in AX)
;============================================================================
        bits 16
        cpu 386
        segment _TEXT public class=CODE use16
        global  g_xfer_unreal_

        align 4
gdt:
        dd      0, 0                    ; [0] null descriptor
        dw      0FFFFh, 0000h           ; [1] limit 0-15, base 0-15
        db      00h, 92h, 0CFh, 00h     ; base 16-23, access (data RW), G=1|limit, base 24-31
gdt_end:
gdt_ptr:
        dw      gdt_end - gdt - 1       ; GDT limit
        dd      0                       ; GDT linear base (computed at run time)

;----------------------------------------------------------------------------
g_xfer_unreal_:
        push    bp
        mov     bp, sp
        pushf
        push    ds
        push    es
        push    ebx
        push    ecx
        push    esi
        push    edi

        mov     bx, ax                  ; DS:bx -> op (DS still caller's)
        mov     edi, [bx+0]             ; dst linear
        mov     esi, [bx+4]             ; src linear
        mov     ecx, [bx+8]             ; len

        ; gdt_ptr.base = (CS << 4) + offset(gdt)
        xor     eax, eax
        mov     ax, cs
        shl     eax, 4
        add     eax, gdt
        mov     [cs:gdt_ptr+2], eax

        cld
        cli
        lgdt    [cs:gdt_ptr]
        mov     eax, cr0
        or      al, 1
        mov     cr0, eax                ; -> protected mode
        mov     ax, 8                   ; flat data selector
        mov     ds, ax
        mov     es, ax
        mov     eax, cr0
        and     al, 0FEh
        mov     cr0, eax                ; -> real mode; DS/ES keep the 4 GB limit

        ; copy ESI -> EDI, ECX bytes, 32-bit addressing, bases = 0
        push    ecx
        shr     ecx, 2
        a32 rep movsd
        pop     ecx
        and     ecx, 3
        a32 rep movsb

        pop     edi
        pop     esi
        pop     ecx
        pop     ebx
        pop     es                      ; reload -> real-mode base, 64K limit
        pop     ds
        popf
        pop     bp
        xor     ax, ax                  ; return 0
        ret
