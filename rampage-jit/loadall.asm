;============================================================================
; loadall.asm - 286 LOADALL extended-memory block mover
;
;   void loadall_move(uchar near *buf)
;
; (ck_cpu_type moved to ckcpu.asm (#77): CPU detection is shared by the 286 and
;  386 tiers, but this LOADALL mover is 286-only.)
;
; loadall_move overlays the live CPU context onto a 102-byte buffer whose ES/DS
; descriptor caches + SI/DI/CX were filled by loadall_build_move() (xms_loadall.c),
; saves and copies it to physical 0x800, executes 286 LOADALL (0F 05) -- which
; reloads the hidden segment bases, pointing DS at the source and ES at the
; destination above 1 MB -- then rep-movsw's the block and restores 0x800.
;
; Buffer layout matches the Intel 286 LOADALL format as read by 86Box's
; opLOADALL (MSW +0x06, FLAGS +0x18, IP +0x1A, segs +0x1E.., caches +0x36..).
; GDT/IDT are written in LOADALL's byte order (base then limit) -- NOT the
; SGDT/SIDT order -- and the IDT is forced to the real-mode IVT (base 0, limit
; 0x3FF) so the post-LOADALL `sti` keeps using the real-mode vectors. The
; descriptor *limit* fields are loaded but the 286 keeps the prior real-mode
; effective limit (0xFFFF), so each segment is a 64 KB window; transfers are
; chunked to <=64 KB by loadall_chunk_bytes().
;
; Self-relative offsets here MUST stay in sync with xms_loadall.h. Interrupts
; are masked across the whole sequence (no handler may reload a segment, and the
; IDTR is in flux). The physical 0x800..0x865 bytes (DOS-owned) are preserved.
;
; Build: nasm -f obj loadall.asm -o loadall.obj    (Open Watcom small model)
;============================================================================
        bits 16

;--- LOADALL buffer field offsets (keep in sync with xms_loadall.h) ---
%define OFF_MSW      0x06
%define OFF_FLAGS    0x18
%define OFF_IP       0x1A
%define OFF_DS       0x1E
%define OFF_SS       0x20
%define OFF_CS       0x22
%define OFF_ES       0x24
%define OFF_BP       0x2A
%define OFF_SP       0x2C
%define OFF_ES_DESC  0x36
%define OFF_CS_DESC  0x3C
%define OFF_SS_DESC  0x42
%define OFF_DS_DESC  0x48
%define OFF_GDT      0x4E
%define OFF_IDT      0x5A

        section _BSS class=BSS align=2
loadall_save:   resb 102                ; saved physical 0x800..0x865 (DOS-owned)
loadall_gdt:    resb 6                  ; saved SGDT (limit:2, base:3, pad:1)
loadall_idt:    resb 6                  ; saved SIDT (limit:2, base:3, pad:1)

        section _TEXT public align=16 class=CODE

        global  _loadall_move

;----------------------------------------------------------------------------
; void loadall_move(unsigned char near *buf)   ; buf offset in AX (DS-relative)
;----------------------------------------------------------------------------
_loadall_move:
        push    bp
        mov     bp, sp
        pushf                           ; preserve caller IF across LOADALL
        push    si
        push    di
        push    ds
        push    es
        push    bx
        push    cx
        push    dx

        mov     bx, ax                  ; DS:bx -> buf
        cld
        cli                             ; no interrupt may reload a segment now

        ; --- overlay the live context (DS = DGROUP throughout) ---
        smsw    word [bx+OFF_MSW]       ; MSW (real mode, PE=0)
        mov     word [bx+OFF_FLAGS], 0002h  ; FLAGS: IF=0, DF=0
        mov     word [bx+OFF_IP], .resume   ; resume IP
        mov     [bx+OFF_DS], ds         ; selectors (bases come from the caches)
        mov     [bx+OFF_SS], ss
        mov     [bx+OFF_CS], cs
        mov     [bx+OFF_ES], es
        mov     [bx+OFF_BP], bp
        mov     [bx+OFF_SP], sp         ; SP at LOADALL (balanced push/pop below)

        ; CS descriptor cache: base = CS<<4, real-mode RW access (0x93), limit 0xFFFF.
        ; Real 286 silicon loads 0x93 (not 0x9B) on real-mode far transfers so CS:
        ; writes do not fault #GP before the next far jump/retf reloads CS.
        mov     ax, cs
        mov     dx, ax
        shl     ax, 4
        mov     [bx+OFF_CS_DESC], ax
        mov     ax, dx
        shr     ax, 12
        mov     [bx+OFF_CS_DESC+2], al
        mov     byte [bx+OFF_CS_DESC+3], 93h
        mov     word [bx+OFF_CS_DESC+4], 0FFFFh

        ; SS descriptor cache: base = SS<<4, data (0x93), limit 0xFFFF
        mov     ax, ss
        mov     dx, ax
        shl     ax, 4
        mov     [bx+OFF_SS_DESC], ax
        mov     ax, dx
        shr     ax, 12
        mov     [bx+OFF_SS_DESC+2], al
        mov     byte [bx+OFF_SS_DESC+3], 93h
        mov     word [bx+OFF_SS_DESC+4], 0FFFFh

        ; Preserve live GDTR across LOADALL (SGDT order: [limit:2][base:3][pad:1]
        ; -> LOADALL order: [base:3][0][limit:2])
        sgdt    [loadall_gdt]
        mov     ax, [loadall_gdt+2]
        mov     [bx+OFF_GDT], ax
        mov     al, [loadall_gdt+4]
        mov     [bx+OFF_GDT+2], al
        mov     byte [bx+OFF_GDT+3], 0
        mov     ax, [loadall_gdt+0]
        mov     [bx+OFF_GDT+4], ax

        ; Preserve live IDTR across LOADALL (SIDT order -> LOADALL order)
        sidt    [loadall_idt]
        mov     ax, [loadall_idt+2]
        mov     [bx+OFF_IDT], ax
        mov     al, [loadall_idt+4]
        mov     [bx+OFF_IDT+2], al
        mov     byte [bx+OFF_IDT+3], 0
        mov     ax, [loadall_idt+0]
        mov     [bx+OFF_IDT+4], ax

        ; Mask NMI BEFORE mutating DOS-owned physical 0x800..0x865 so an NMI
        ; handler can never observe a partial LOADALL image or hidden DS/ES
        ; bases (HR4). Port 70h is write-only on IBM AT/286; 8Fh/0Fh + dummy
        ; 71h read is the canonical AT NMI mask/unmask leaving index at 0Fh.
        mov     al, 8Fh
        out     70h, al
        in      al, 71h

        ; --- save physical 0x800..0x865 -> loadall_save (DGROUP) ---
        push    ds
        mov     ax, ds                  ; AX = DGROUP (resident)
        mov     es, ax                  ; ES = DGROUP (dest)
        xor     ax, ax
        mov     ds, ax                  ; DS = 0 (src: phys 0x800)
        mov     si, 0800h
        mov     di, loadall_save
        mov     cx, 51
        rep     movsw
        pop     ds                      ; DS = DGROUP again

        ; --- copy the 102-byte buffer -> physical 0x800 ---
        push    ds
        mov     si, bx                  ; DS:si = DGROUP:buf
        xor     ax, ax
        mov     es, ax                  ; ES = 0
        mov     di, 0800h
        mov     cx, 51
        rep     movsw
        pop     ds

        db      0Fh, 05h                ; LOADALL
.resume:
        ; DS.base=src, ES.base=dst, SI=DI=0, CX=words, DF=0, SS:SP intact
        rep     movsw                   ; the block move

        ; --- unwind: reload DS/ES selectors, then restore phys 0x800 ---
        pop     dx
        pop     cx
        pop     bx
        pop     es                      ; reload selector -> base = sel<<4
        pop     ds                      ; reload selector -> DGROUP addressable
        mov     si, loadall_save        ; DS:si = DGROUP:loadall_save
        xor     ax, ax
        mov     es, ax                  ; ES = 0 (dest: phys 0x800)
        mov     di, 0800h
        mov     cx, 51
        rep     movsw                   ; restore the displaced bytes

        ; Unmask NMI only after real-mode DS/ES and phys 0x800 are fully restored
        mov     al, 0Fh
        out     70h, al
        in      al, 71h

        pop     di                      ; caller di
        pop     si                      ; caller si
        popf                            ; restore caller IF (never force STI!)
        pop     bp                      ; caller bp
        ret
