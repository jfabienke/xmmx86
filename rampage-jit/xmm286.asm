;============================================================================
; xmm286.asm - XMM286 DOS device driver (DEVICE=XMM286.SYS)
;
; Wraps the validated XMS engine (xms_core/xms_a20/xms_hma/xms_emb/xms_umb/
; ext_mem, small model) as a loadable character device named XMSXXXX0. At init
; it zeroes BSS, sizes memory + initialises the managers, and hooks INT 2Fh;
; thereafter programs detect the XMM via INT 2Fh AX=4300h (-> AL=80h) and fetch
; the entry point via AX=4310h (-> ES:BX). The entry point marshals CPU
; registers into the xms_regs_t block and calls the C dispatcher.
;
; Single segment (dosseg raw-bin merge => CS=DS=DGROUP, header at offset 0). The
; engine is small model, which REQUIRES SS=DS, so both the init and the entry
; point switch to a private driver stack (SS=DS=CS) around the C calls -- and
; the entry point restores the caller's DS/ES/SS:SP before returning (an XMS
; call must preserve them). Everything is kept resident for bring-up simplicity.
;
; Build: nasm -f obj xmm286.asm ; wlink op dosseg format raw bin library clibs.
; Watcom register calling => C symbols carry a trailing underscore.
;============================================================================
        bits 16
        cpu 286

        segment _TEXT public align=1 class=CODE use16
;----------------------------------------------------------------------------
; Copydown split (#66): resident code/data/BSS live in _TEXT/_DATA/_BSS; the
; init-only code lives in the _ITEXT segment, which is ordered LAST (after _BSS)
; so the driver reports its resident end at init_base and DOS reclaims _ITEXT.
; All segments share DGROUP (single segment, CS=DS=DGROUP at offset 0), so the
; init code runs at the same CS as the resident code -- it is simply discarded
; after INIT returns. The link ORDER directive forces _ITEXT after _BSS, which
; also makes wlink emit _BSS into the raw image as zeros (so it need not be
; zeroed at runtime, though INIT still does for safety).
;----------------------------------------------------------------------------
        group DGROUP _TEXT _ITEXT

        extern xms_driver_init_         ; int  xms_driver_init(unsigned hmamin, unsigned nh)
        extern xms_dispatch_            ; void xms_dispatch(xms_regs_t *r)
        extern _edata                   ; end of initialised data (= start of BSS)

;----------------------------------------------------------------------------
; Device header (must be at offset 0 of the loaded image)
;----------------------------------------------------------------------------
header:
        dd      -1                      ; link to next device (DOS fills)
        dw      08000h                  ; attributes: character device
        dw      strategy                ; strategy routine
        dw      interrupt               ; interrupt routine
        db      'XMSXXXX0'              ; device name (8 bytes)

;----------------------------------------------------------------------------
; Resident data
;----------------------------------------------------------------------------
rh_off  dw      0                       ; request-header offset (from strategy)
rh_seg  dw      0                       ; request-header segment
old_2f  dd      0                       ; previous INT 2Fh vector
save_ss dw      0                       ; caller SS/SP saved across the stack switch
save_sp dw      0
g_regs  times 8 dw 0                    ; xms_regs_t: ax,bx,cx,dx,si,di,ds,es

;----------------------------------------------------------------------------
; Strategy: DOS passes the request header in ES:BX; stash it.
;----------------------------------------------------------------------------
strategy:
        mov     [cs:rh_off], bx
        mov     [cs:rh_seg], es
        retf

;----------------------------------------------------------------------------
; Interrupt: process the request. Command 0 = INIT; all else = done.
;----------------------------------------------------------------------------
interrupt:
        pusha
        push    ds
        push    es
        mov     ax, cs
        mov     ds, ax                  ; DS = CS

        les     bx, [rh_off]            ; ES:BX -> request header
        cmp     byte [es:bx+2], 0       ; command 0 = INIT?
        jne     .done
        call    do_init
.done:
        les     bx, [rh_off]
        mov     word [es:bx+3], 0100h   ; status = done
        pop     es
        pop     ds
        popa
        retf

;----------------------------------------------------------------------------
; INT 2Fh hook: AX=4300h -> AL=80h (installed); AX=4310h -> ES:BX = entry;
; everything else chains to the previous handler.
;----------------------------------------------------------------------------
int2f_handler:
        cmp     ax, 4300h
        je      .installed
        cmp     ax, 4310h
        je      .getentry
        jmp     far [cs:old_2f]
.installed:
        mov     al, 80h
        iret
.getentry:
        push    cs
        pop     es
        mov     bx, xms_entry
        iret

;----------------------------------------------------------------------------
; XMS entry point (far-called by clients): AH = function.
; Save regs -> private stack (SS=DS=CS) -> xms_dispatch(&g_regs) -> restore the
; caller's stack AND DS/ES -> load the result regs -> retf. An XMS call must
; preserve the caller's DS/ES/SS:SP (only AX/BX/CX/DX/SI/DI carry results).
;----------------------------------------------------------------------------
xms_entry:
        mov     [cs:g_regs+0], ax
        mov     [cs:g_regs+2], bx
        mov     [cs:g_regs+4], cx
        mov     [cs:g_regs+6], dx
        mov     [cs:g_regs+8], si
        mov     [cs:g_regs+10], di
        mov     [cs:g_regs+12], ds
        mov     [cs:g_regs+14], es

        mov     [cs:save_ss], ss
        mov     [cs:save_sp], sp
        mov     ax, cs
        cli
        mov     ss, ax
        mov     sp, drv_stack_top
        sti
        mov     ds, ax
        mov     es, ax

        mov     ax, g_regs              ; &g_regs (near) -> AX (register calling)
        call    xms_dispatch_

        cli
        mov     ss, [cs:save_ss]
        mov     sp, [cs:save_sp]
        sti

        mov     ax, [cs:g_regs+0]
        mov     bx, [cs:g_regs+2]
        mov     cx, [cs:g_regs+4]
        mov     dx, [cs:g_regs+6]
        mov     si, [cs:g_regs+8]
        mov     di, [cs:g_regs+10]
        mov     es, [cs:g_regs+14]      ; restore caller ES (preserved across the call)
        mov     ds, [cs:g_regs+12]      ; restore caller DS (last: reads above used CS:)
        retf

;----------------------------------------------------------------------------
; Private driver stack (RESIDENT: used by xms_entry at runtime). Kept in _TEXT
; so drv_stack_top is a DGROUP offset that matches SS=DS=CS -- no `wrt`.
;----------------------------------------------------------------------------
        align   2
drv_stack:      times 1024 db 0
drv_stack_top:

;============================================================================
; Init-only code (_ITEXT) -- ordered LAST (after _BSS) and reclaimed by DOS
; after INIT returns. init_base is the resident end reported to DOS. This code
; runs at CS=DGROUP like everything else; it is simply discarded afterwards.
;============================================================================
        segment _ITEXT public align=2 class=ITEXT use16
init_base:

;----------------------------------------------------------------------------
; do_init: zero resident BSS, init the managers (on a private stack, SS=DS=CS,
; as the small-model C requires), then hook INT 2Fh + report the resident end
; (init_base) on the DOS init stack (DOS init services dislike a switched stack).
;----------------------------------------------------------------------------
do_init:
        ; zero resident BSS [_edata, init_base)  (DS=CS already; on the DOS stack)
        push    es
        push    di
        mov     ax, cs
        mov     es, ax
        mov     di, _edata
        mov     cx, init_base
        sub     cx, di
        xor     al, al
        rep     stosb
        pop     di
        pop     es

        ; --- private stack ONLY around the small-model C init ---
        mov     [cs:save_ss], ss
        mov     [cs:save_sp], sp
        mov     ax, cs
        cli
        mov     ss, ax
        mov     sp, drv_stack_top
        sti
        mov     ds, ax
        xor     ax, ax                  ; xms_driver_init(0 /*hmamin*/, 32 /*nh*/)
        mov     dx, 32
        call    xms_driver_init_
        cli
        mov     ss, [cs:save_ss]
        mov     sp, [cs:save_sp]
        sti
        mov     ax, cs
        mov     ds, ax                  ; restore DS=CS for the rest

        ; --- INT 2Fh hook on the DOS init stack ---
        mov     ax, 352Fh
        int     21h                     ; ES:BX = old handler
        mov     [cs:old_2f], bx
        mov     [cs:old_2f+2], es
        push    ds
        mov     ax, cs
        mov     ds, ax
        mov     dx, int2f_handler
        mov     ax, 252Fh
        int     21h
        pop     ds

        ; report resident end = init_base: DOS reclaims _ITEXT (this code) above it
        les     bx, [rh_off]
        mov     word [es:bx+14], init_base
        mov     word [es:bx+16], cs
        ret
