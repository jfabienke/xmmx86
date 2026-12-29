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
        sub     sp, 6                   ; [bp-6] saved caller GDTR (6 bytes)
        pushf                           ; [bp-8] caller FLAGS (incl. IF & DF)
        push    eax                     ; preserve caller EAX[31:16]!
        push    ds
        push    es
        push    ebx
        push    ecx
        push    edx
        push    esi
        push    edi

        ; Refuse cleanly in V86 / protected mode (PE=1) instead of faulting #GP(0)
        smsw    dx
        test    dl, 1
        jnz     .fail

        mov     bx, ax                  ; DS:bx -> op (DS still caller's)
        mov     edi, [bx+0]             ; dst linear
        mov     esi, [bx+4]             ; src linear
        mov     edx, [bx+8]             ; total remaining bytes

        ; Save caller GDTR and compute gdt_ptr.base = (CS << 4) + offset(gdt)
        sgdt    [bp-6]
        xor     eax, eax
        mov     ax, cs
        shl     eax, 4
        add     eax, gdt
        mov     [cs:gdt_ptr+2], eax

        cld
        test    edx, edx
        jz      .ok

        ; Chunk in <= 64 KB passes so hardware IRQs are serviced between chunks
        ; (if caller had IF=1), re-arming unreal mode per chunk in case an ISR
        ; entered protected mode and shrank DS/ES limits back to 64 KB.
.chunk:
        mov     ecx, edx
        cmp     ecx, 00010000h
        jbe     .clen
        mov     ecx, 00010000h
.clen:
        sub     edx, ecx

        cli
        lgdt    [cs:gdt_ptr]
        mov     eax, cr0
        or      al, 1
        mov     cr0, eax                ; -> protected mode
        mov     ax, 8                   ; flat 4 GB data selector
        mov     ds, ax
        mov     es, ax
        mov     eax, cr0
        and     al, 0FEh
        mov     cr0, eax                ; -> real mode; DS/ES keep 4 GB limit
        xor     ax, ax                  ; load base=0 selector so NMI push/pop DS/ES
        mov     ds, ax                  ; stays base=0 instead of shifting +0x80!
        mov     es, ax

        ; copy ESI -> EDI, ECX bytes, 32-bit addressing, bases = 0
        mov     ebx, ecx
        shr     ecx, 2
        a32 rep movsd
        mov     ecx, ebx
        and     ecx, 3
        a32 rep movsb

        ; Restore caller GDTR before any brief IRQ window
        lgdt    [bp-6]
        test    edx, edx
        jz      .ok
        test    byte [bp-7], 02h        ; caller had IF=1?
        jz      .chunk
        sti
        nop
        jmp     .chunk

.ok:
        pop     edi
        pop     esi
        pop     edx
        pop     ecx
        pop     ebx
        pop     es                      ; reload -> real-mode base, 64K limit
        pop     ds
        pop     eax                     ; restores EAX[31:16]
        xor     ax, ax                  ; return 0
        popf
        mov     sp, bp
        pop     bp
        ret

.fail:
        pop     edi
        pop     esi
        pop     edx
        pop     ecx
        pop     ebx
        pop     es
        pop     ds
        pop     eax                     ; restores EAX[31:16]
        mov     ax, 0FFFFh              ; return -1 (V86/PM unavailable)
        popf
        mov     sp, bp
        pop     bp
        ret
