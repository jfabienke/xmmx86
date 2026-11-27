;============================================================================
; prasm.asm - STANDALONE 286 LOADALL probes (share NO code with the resident
; loadall.asm / xms_loadall.c mover). Two entry points, identical LOADALL setup
; (DS.base = 0x00100000), differing ONLY in how they touch that segment:
;
;   probe_read()     : ONE plain byte read   `mov bl,[0]`         (no REP)
;   probe_read_rep() : a string read          `rep movsw` (8 words, DS->low mem)
;
; Both stash a "reached" sentinel (0xE7 @ phys 0x4F1) + the first byte read
; (@ phys 0x4F0) via DS=0 immediately after the access, so the C harness gets a
; bulletproof signal even if the later restore is imperfect. If one variant
; freezes and the other completes, that isolates the trigger to the REP string
; read through a cached base >=1MB -- in code entirely independent of our mover.
;
; Watcom small model, register calling:  unsigned probe_read(void);
;                                         unsigned probe_read_rep(void);
; Build: nasm -f obj prasm.asm -o prasm.obj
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
pbuf:   resb 102
psave:  resb 102

        section _TEXT public align=16 class=CODE
        global  _probe_read
        global  _probe_read_rep

;--- fill the common LOADALL context into pbuf (bx=pbuf, DS=DGROUP) -----------
; caller has already: pushed regs, cli, cld, bx=pbuf, zeroed pbuf, and MUST set
; OFF_IP (resume) itself. ES cache defaults to ES<<4 here; the rep variant
; overrides ES/SI/DI/CX afterwards.
%macro BUILD_CTX 0
        smsw    word [bx+OFF_MSW]
        mov     word [bx+OFF_FLAGS], 0x0002
        mov     [bx+OFF_DS], ds
        mov     [bx+OFF_SS], ss
        mov     [bx+OFF_CS], cs
        mov     [bx+OFF_ES], es
        mov     [bx+OFF_BP], bp
        mov     [bx+OFF_SP], sp
        ; CS cache: base CS<<4, code 0x9B, limit 0xFFFF
        mov     ax, cs
        mov     dx, ax
        shl     ax, 4
        mov     [bx+OFF_CS_DESC], ax
        mov     ax, dx
        shr     ax, 12
        mov     [bx+OFF_CS_DESC+2], al
        mov     byte [bx+OFF_CS_DESC+3], 0x9B
        mov     word [bx+OFF_CS_DESC+4], 0xFFFF
        ; SS cache: base SS<<4, data 0x93
        mov     ax, ss
        mov     dx, ax
        shl     ax, 4
        mov     [bx+OFF_SS_DESC], ax
        mov     ax, dx
        shr     ax, 12
        mov     [bx+OFF_SS_DESC+2], al
        mov     byte [bx+OFF_SS_DESC+3], 0x93
        mov     word [bx+OFF_SS_DESC+4], 0xFFFF
        ; ES cache: base ES<<4, data 0x93 (rep variant overrides)
        mov     ax, es
        mov     dx, ax
        shl     ax, 4
        mov     [bx+OFF_ES_DESC], ax
        mov     ax, dx
        shr     ax, 12
        mov     [bx+OFF_ES_DESC+2], al
        mov     byte [bx+OFF_ES_DESC+3], 0x93
        mov     word [bx+OFF_ES_DESC+4], 0xFFFF
        ; DS cache: base 0x00100000, data 0x93     <-- THE TEST
        mov     word [bx+OFF_DS_DESC], 0x0000
        mov     byte [bx+OFF_DS_DESC+2], 0x10
        mov     byte [bx+OFF_DS_DESC+3], 0x93
        mov     word [bx+OFF_DS_DESC+4], 0xFFFF
        ; GDT base 0 / limit 0xFFFF ; IDT = IVT (base 0 / limit 0x3FF)
        xor     ax, ax
        mov     [bx+OFF_GDT], ax
        mov     [bx+OFF_GDT+2], al
        mov     word [bx+OFF_GDT+4], 0xFFFF
        mov     [bx+OFF_IDT], ax
        mov     [bx+OFF_IDT+2], al
        mov     word [bx+OFF_IDT+4], 0x03FF
%endmacro

;--- save phys 0x800 -> psave, copy pbuf -> phys 0x800, then LOADALL ----------
%macro DO_LOADALL 0
        push    ds
        mov     ax, ds
        mov     es, ax
        xor     ax, ax
        mov     ds, ax
        mov     si, 0x800
        mov     di, psave
        mov     cx, 51
        rep     movsw
        pop     ds
        push    ds
        mov     si, bx
        xor     ax, ax
        mov     es, ax
        mov     di, 0x800
        mov     cx, 51
        rep     movsw
        pop     ds
        db      0x0F, 0x05                 ; LOADALL
%endmacro

;--- stash sentinel+byte via DS=0, restore phys 0x800, epilogue ---------------
; expects: BL = the byte to report. clobbers ax,cx,si,di,ds,es.
%macro FINISH 0
        xor     ax, ax
        mov     ds, ax                     ; DS = 0
        mov     [0x04F0], bl               ; phys 0x4F0 = byte read
        mov     byte [0x04F1], 0xE7        ; phys 0x4F1 = "reached" sentinel
        mov     ax, ss                     ; SS==DGROUP small model
        mov     ds, ax
        push    ds
        mov     si, psave
        xor     ax, ax
        mov     es, ax
        mov     di, 0x800
        mov     cx, 51
        cld
        rep     movsw
        pop     ds
        xor     ah, ah
        mov     al, bl                     ; return AX = byte
        cld
        pop     es
        pop     ds
        pop     di
        pop     si
        pop     dx
        pop     cx
        pop     bx
        sti
        pop     bp
        ret
%endmacro

;----------------------------------------------------------------------------
; unsigned probe_read(void);        single `mov bl,[0]` read (no REP)
;----------------------------------------------------------------------------
_probe_read:
        push    bp
        mov     bp, sp
        push    bx
        push    cx
        push    dx
        push    si
        push    di
        push    ds
        push    es
        cli
        cld
        mov     bx, pbuf
        mov     ax, ds
        mov     es, ax
        mov     di, bx
        xor     ax, ax
        mov     cx, 51
        rep     stosw
        BUILD_CTX
        mov     word [bx+OFF_IP], .resume
        DO_LOADALL
.resume:
        cld
        mov     bl, [0]                    ; THE SINGLE READ (DS.base=0x100000)
        FINISH

;----------------------------------------------------------------------------
; unsigned probe_read_rep(void);    `rep movsw` string read (8 words)
;----------------------------------------------------------------------------
_probe_read_rep:
        push    bp
        mov     bp, sp
        push    bx
        push    cx
        push    dx
        push    si
        push    di
        push    ds
        push    es
        cli
        cld
        mov     bx, pbuf
        mov     ax, ds
        mov     es, ax
        mov     di, bx
        xor     ax, ax
        mov     cx, 51
        rep     stosw
        BUILD_CTX
        mov     word [bx+OFF_IP], .resumer
        ; override: ES base = 0 (write to low phys), SI=0, DI=0x600, CX=8
        mov     word [bx+OFF_ES_DESC], 0
        mov     byte [bx+OFF_ES_DESC+2], 0
        mov     word [bx+OFF_SI], 0
        mov     word [bx+OFF_DI], 0x0600
        mov     word [bx+OFF_CX], 8
        mov     word [bx+OFF_ES], 0        ; ES selector 0
        DO_LOADALL
.resumer:
        cld
        rep     movsw                      ; THE STRING READ: DS:SI(0x100000)->ES:DI(0x600)
        ; recover first byte read from phys 0x600
        xor     ax, ax
        mov     ds, ax
        mov     bl, [0x0600]
        FINISH
