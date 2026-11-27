;============================================================================
; loadmin.asm - MINIMAL standalone 286 LOADALL word-mover (bug repro for #7389)
;
;   void min_move(unsigned long ds_base, unsigned long es_base);
;
; Deliberately shares NO code with the production loadall.asm / xms_loadall.c:
; it builds the entire 286 LOADALL table itself, then moves ONE word from
; DS:0 (base = ds_base) to ES:0 (base = es_base). Used to isolate whether the
; extended-DS-read hang is in 86Box's LOADALL/read path (emulator) or in our
; production mover. Call it once with es_base >= 1 MB (write to extended -> works)
; and once with ds_base >= 1 MB (read from extended -> hangs on affected 86Box).
;
; Table field offsets match 86Box's opLOADALL (MSW +0x06 .. caches +0x36..),
; the same layout the production mover uses. Real mode is preserved (PE stays 0),
; IDTR is forced to the real-mode IVT, and the DOS-owned physical 0x800..0x865
; bytes are saved and restored around the LOADALL.
;
; Build: nasm -f obj loadmin.asm -o loadmin.obj   (Open Watcom small model)
;============================================================================
        bits 16

%define OFF_MSW      0x06
%define OFF_FLAGS    0x18
%define OFF_IP       0x1A
%define OFF_DS       0x1E
%define OFF_SS       0x20
%define OFF_CS       0x22
%define OFF_ES       0x24
%define OFF_DI       0x26
%define OFF_SI       0x28
%define OFF_BP       0x2A
%define OFF_SP       0x2C
%define OFF_CX       0x32
%define OFF_ES_DESC  0x36
%define OFF_CS_DESC  0x3C
%define OFF_SS_DESC  0x42
%define OFF_DS_DESC  0x48
%define OFF_GDT      0x4E
%define OFF_IDT      0x5A

        section _BSS class=BSS align=2
mv_buf:   resb 102          ; the LOADALL table we build
mv_save:  resb 102          ; saved physical 0x800..0x865 (DOS-owned)
mv_dsb:   resd 1            ; ds_base arg (source segment base)
mv_esb:   resd 1            ; es_base arg (dest segment base)

        section _TEXT public align=16 class=CODE
        global  _min_move

; void min_move(unsigned long ds_base, unsigned long es_base)
;   pragma aux: ds_base in DX:AX, es_base in CX:BX
_min_move:
        mov     [mv_dsb], ax            ; stash args before we clobber regs
        mov     [mv_dsb+2], dx
        mov     [mv_esb], bx
        mov     [mv_esb+2], cx

        push    bp
        mov     bp, sp
        push    si
        push    di
        push    ds
        push    es
        push    bx
        push    cx
        push    dx
        cld
        cli

        ; --- zero the whole table (DS = DGROUP throughout) ---
        push    ds
        pop     es                      ; ES = DGROUP
        mov     di, mv_buf
        mov     cx, 51
        xor     ax, ax
        rep     stosw

        mov     bx, mv_buf

        ; --- live context so we return to real mode at .resume ---
        smsw    word [bx+OFF_MSW]       ; MSW (PE stays 0)
        mov     word [bx+OFF_FLAGS], 0002h
        mov     word [bx+OFF_IP], .resume
        mov     [bx+OFF_DS], ds
        mov     [bx+OFF_SS], ss
        mov     [bx+OFF_CS], cs
        mov     [bx+OFF_ES], es
        mov     [bx+OFF_BP], bp
        mov     [bx+OFF_SP], sp

        ; CS cache: base = CS<<4, code (0x9B), limit 0xFFFF
        mov     ax, cs
        mov     dx, ax
        shl     ax, 4
        mov     [bx+OFF_CS_DESC], ax
        mov     ax, dx
        shr     ax, 12
        mov     [bx+OFF_CS_DESC+2], al
        mov     byte [bx+OFF_CS_DESC+3], 9Bh
        mov     word [bx+OFF_CS_DESC+4], 0FFFFh

        ; SS cache: base = SS<<4, data (0x93), limit 0xFFFF
        mov     ax, ss
        mov     dx, ax
        shl     ax, 4
        mov     [bx+OFF_SS_DESC], ax
        mov     ax, dx
        shr     ax, 12
        mov     [bx+OFF_SS_DESC+2], al
        mov     byte [bx+OFF_SS_DESC+3], 93h
        mov     word [bx+OFF_SS_DESC+4], 0FFFFh

        ; ES cache: base = es_base (destination), data, limit 0xFFFF
        mov     ax, [mv_esb]
        mov     [bx+OFF_ES_DESC], ax
        mov     al, [mv_esb+2]
        mov     [bx+OFF_ES_DESC+2], al
        mov     byte [bx+OFF_ES_DESC+3], 93h
        mov     word [bx+OFF_ES_DESC+4], 0FFFFh

        ; DS cache: base = ds_base (source), data, limit 0xFFFF
        mov     ax, [mv_dsb]
        mov     [bx+OFF_DS_DESC], ax
        mov     al, [mv_dsb+2]
        mov     [bx+OFF_DS_DESC+2], al
        mov     byte [bx+OFF_DS_DESC+3], 93h
        mov     word [bx+OFF_DS_DESC+4], 0FFFFh

        ; one word, from offset 0 in each segment
        mov     word [bx+OFF_DI], 0
        mov     word [bx+OFF_SI], 0
        mov     word [bx+OFF_CX], 1

        ; GDT unused: base 0, limit 0xFFFF
        xor     ax, ax
        mov     [bx+OFF_GDT], ax
        mov     [bx+OFF_GDT+2], al
        mov     word [bx+OFF_GDT+4], 0FFFFh
        ; IDT: real-mode IVT (base 0, limit 0x3FF)
        mov     [bx+OFF_IDT], ax
        mov     [bx+OFF_IDT+2], al
        mov     word [bx+OFF_IDT+4], 03FFh

        ; --- save physical 0x800..0x865 -> mv_save ---
        push    ds
        mov     ax, ds
        mov     es, ax                  ; ES = DGROUP (dest)
        xor     ax, ax
        mov     ds, ax                  ; DS = 0 (src: phys 0x800)
        mov     si, 0800h
        mov     di, mv_save
        mov     cx, 51
        rep     movsw
        pop     ds

        ; --- copy the table -> physical 0x800 ---
        push    ds
        mov     si, mv_buf
        xor     ax, ax
        mov     es, ax
        mov     di, 0800h
        mov     cx, 51
        rep     movsw
        pop     ds

        db      0Fh, 05h                ; LOADALL
.resume:
        rep     movsw                   ; the 1-word move (DS.base=src, ES.base=dst)

        ; --- unwind ---
        pop     dx
        pop     cx
        pop     bx
        pop     es
        pop     ds                      ; DGROUP addressable again
        mov     si, mv_save
        xor     ax, ax
        mov     es, ax                  ; ES = 0 (dest: phys 0x800)
        mov     di, 0800h
        mov     cx, 51
        rep     movsw                   ; restore DOS-owned bytes
        pop     di
        pop     si
        pop     bp
        sti
        ret
