;============================================================================
; loadall.asm - 286 LOADALL CPU probe + extended-memory block mover
;
;   int  ck_cpu_type(void)            -> 0=8086/88, 2=80286, 3=80386+
;   void loadall_move(uchar near *buf)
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

        section _TEXT public align=16 class=CODE

        global  _ck_cpu_type
        global  _loadall_move

;----------------------------------------------------------------------------
; int ck_cpu_type(void) -> AX   (FLAGS bits 12-15 behaviour)
;----------------------------------------------------------------------------
_ck_cpu_type:
        pushf
        xor     ax, ax
        push    ax
        popf                            ; try to clear FLAGS bits 12-15
        pushf
        pop     ax
        and     ax, 0F000h
        cmp     ax, 0F000h
        je      .c8086                  ; stuck high -> 8086/88
        mov     ax, 0F000h
        push    ax
        popf                            ; try to set bits 12-15
        pushf
        pop     ax
        and     ax, 0F000h
        jz      .c286                   ; stuck low -> 80286
        mov     ax, 3
        jmp     .cdone
.c286:  mov     ax, 2
        jmp     .cdone
.c8086: xor     ax, ax
.cdone: popf
        ret

;----------------------------------------------------------------------------
; void loadall_move(unsigned char near *buf)   ; buf offset in AX (DS-relative)
;----------------------------------------------------------------------------
_loadall_move:
        push    bp
        mov     bp, sp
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

        ; CS descriptor cache: base = CS<<4, code (0x9B), limit 0xFFFF
        mov     ax, cs
        mov     dx, ax
        shl     ax, 4
        mov     [bx+OFF_CS_DESC], ax
        mov     ax, dx
        shr     ax, 12
        mov     [bx+OFF_CS_DESC+2], al
        mov     byte [bx+OFF_CS_DESC+3], 9Bh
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

        ; GDT (unused in real mode): base 0, limit 0xFFFF
        xor     ax, ax
        mov     [bx+OFF_GDT], ax
        mov     [bx+OFF_GDT+2], al
        mov     word [bx+OFF_GDT+4], 0FFFFh

        ; IDT: real-mode IVT base 0, limit 0x3FF (so post-LOADALL sti is safe)
        mov     [bx+OFF_IDT], ax
        mov     [bx+OFF_IDT+2], al
        mov     word [bx+OFF_IDT+4], 03FFh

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
        pop     di                      ; caller di
        pop     si                      ; caller si
        pop     bp                      ; caller bp
        sti
        ret
