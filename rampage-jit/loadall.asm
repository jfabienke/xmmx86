;============================================================================
; loadall.asm - 286 LOADALL CPU probe + extended-memory block mover
;
;   int  ck_cpu_type(void)            -> 0=8086/88, 2=80286, 3=80386+
;   void loadall_move(uchar near *buf)
;
; loadall_move overlays the live CPU context onto a 102-byte buffer whose
; ES/DS descriptor caches + SI/DI/CX were filled by loadall_build_move(), copies
; it to physical 0x800, executes 286 LOADALL (0F 05) -- which reloads the hidden
; segment bases, pointing DS at the source and ES at the destination above 1 MB
; -- and then rep-movsw's the block. GDTR/IDTR are snapshotted (SGDT/SIDT) so
; LOADALL restores them unchanged; the segment selectors are restored afterwards
; by reloading them (base recomputed as sel<<4).
;
; !! BRING-UP DRAFT -- the execution path is UNVALIDATED. The exact 286 LOADALL
; !! buffer layout (descriptor-cache vs GDTR/IDTR formats), the SS:SP/resume
; !! handling, and interrupt/NMI safety MUST be confirmed against the reference
; !! and exercised on 86Box at packaging (#61) before this is trusted. The
; !! host-tested C builder (xms_loadall.c) is the verified layout spec.
;
; Build: nasm -f obj loadall.asm -o loadall.obj    (Open Watcom small model)
;============================================================================
        bits 16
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

        mov     bx, ax                  ; bx -> buf (DS:bx)
        cld
        cli                             ; no interrupt may reload a segment now

        ; --- live context into the buffer ---
        mov     word [bx+12h], 0002h    ; FLAGS: IF=0, DF=0
        smsw    word [bx+06h]           ; MSW (real mode, PE=0)
        sgdt    [bx+48h]                ; preserve GDTR
        sidt    [bx+54h]                ; preserve IDTR (else interrupts break)
        mov     [bx+18h], ds            ; selectors (bases come from the caches)
        mov     [bx+1Ah], ss
        mov     [bx+1Ch], cs
        mov     [bx+1Eh], es
        mov     [bx+24h], bp
        mov     word [bx+14h], .resume  ; IP = resume offset

        ; CS descriptor cache: base = CS<<4, code, 64K
        mov     ax, cs
        mov     dx, ax
        shl     ax, 4
        mov     [bx+36h], ax
        mov     ax, dx
        shr     ax, 12
        mov     [bx+38h], al
        mov     byte [bx+39h], 9Bh
        mov     word [bx+3Ah], 0FFFFh

        ; SS descriptor cache: base = SS<<4, data, 64K
        mov     ax, ss
        mov     dx, ax
        shl     ax, 4
        mov     [bx+3Ch], ax
        mov     ax, dx
        shr     ax, 12
        mov     [bx+3Eh], al
        mov     byte [bx+3Fh], 93h
        mov     word [bx+40h], 0FFFFh

        mov     [bx+26h], sp            ; SP LOADALL will restore (copy below is balanced)

        ; --- copy 102 bytes to physical 0x800 (0000:0800) ---
        push    ds
        mov     si, bx
        xor     ax, ax
        mov     es, ax
        mov     di, 0800h
        mov     cx, 51
        rep     movsw
        pop     ds

        db      0Fh, 05h                ; LOADALL
.resume:
        ; DS.base=src, ES.base=dst, SI=DI=0, CX=words, DF=0, SS:SP intact
        rep     movsw

        pop     dx
        pop     cx
        pop     bx
        pop     es                      ; reload selector -> base = sel<<4
        pop     ds                      ; reload selector -> base = sel<<4
        pop     di
        pop     si
        pop     bp
        sti
        ret
