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
        dw      0FFFFh, 0000h           ; [1] 08h: flat 4 GB data (G=1, D/B=1)
        db      00h, 92h, 0CFh, 00h
        dw      0FFFFh, 0000h           ; [2] 10h: real-mode 64 KB data (G=0, D/B=0)
        db      00h, 92h, 00h, 00h
gdt_end:
gdt_ptr:
        dw      gdt_end - gdt - 1       ; GDT limit
        dd      0                       ; GDT linear base (computed at run time)

;----------------------------------------------------------------------------
g_xfer_unreal_:
        push    bp
        mov     bp, sp
        sub     sp, 6                   ; [bp-6] saved caller GDTR (6 bytes, 32-bit base)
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

        ; Save full 32-bit caller GDTR (o32!) and compute gdt_ptr.base
        o32 sgdt [bp-6]
        xor     eax, eax
        mov     ax, cs
        shl     eax, 4
        add     eax, gdt
        mov     [cs:gdt_ptr+2], eax

        cld
        test    edx, edx
        jz      .ok_nopm

        ; Chunk in <= 4 KB passes so worst-case CLI/NMI-masked latency is tiny.
        ; NMI stays masked across the ENTIRE protected-mode toggle, 4 KB copy,
        ; 64 KB hidden-limit restore, and caller 32-bit GDTR restore, so neither
        ; NMI nor any inter-chunk IRQ ever observes private GDTR or 4 GB limits!
        ; (Port 70h is write-only on PC/AT/386; 8Fh/0Fh + dummy 71h read is the
        ; canonical IBM AT NMI mask/unmask leaving CMOS index at safe 0Fh.)
.chunk:
        mov     ecx, edx
        cmp     ecx, 00001000h          ; 4 KB per chunk (HR4)
        jbe     .clen
        mov     ecx, 00001000h
.clen:
        sub     edx, ecx

        cli
        mov     al, 8Fh                 ; mask NMI across PM + copy + restore
        out     70h, al
        in      al, 71h
        o32 lgdt [cs:gdt_ptr]
        mov     eax, cr0
        or      al, 1
        mov     cr0, eax                ; -> protected mode
        mov     ax, 8                   ; flat 4 GB data selector
        mov     ds, ax
        mov     es, ax
        mov     eax, cr0
        and     al, 0FEh
        mov     cr0, eax                ; -> real mode; DS/ES keep 4 GB limit
        xor     ax, ax                  ; load base=0 selector
        mov     ds, ax
        mov     es, ax

        ; copy ESI -> EDI, ECX bytes (<= 4 KB), 32-bit addressing, bases = 0
        mov     ebx, ecx
        shr     ecx, 2
        a32 rep movsd
        mov     ecx, ebx
        and     ecx, 3
        a32 rep movsb

        ; Restore standard 64 KB real-mode hidden limits on DS/ES AND full
        ; 32-bit caller GDTR BEFORE unmasking NMI or opening the IRQ window!
        mov     eax, cr0
        or      al, 1
        mov     cr0, eax
        mov     ax, 10h                 ; 64 KB data selector (G=0, limit=0FFFFh)
        mov     ds, ax
        mov     es, ax
        mov     eax, cr0
        and     al, 0FEh
        mov     cr0, eax
        xor     ax, ax                  ; real-mode base=0 with 64 KB limit
        mov     ds, ax
        mov     es, ax
        o32 lgdt [bp-6]                 ; restore full 32-bit caller GDTR
        mov     al, 0Fh                 ; unmask NMI now that CPU state is normal
        out     70h, al
        in      al, 71h

        test    edx, edx
        jz      .ok_nopm
        test    byte [bp-7], 02h        ; caller had IF=1?
        jz      .chunk
        sti
        nop
        jmp     .chunk

.ok_nopm:
        pop     edi
        pop     esi
        pop     edx
        pop     ecx
        pop     ebx
        pop     es                      ; reload real-mode selector (64K limit restored)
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
