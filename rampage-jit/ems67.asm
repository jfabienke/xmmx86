;============================================================================
; ems67.asm - INT 67h handler trampoline (tier-0 / 8088)
;
; The resident asm side of the EMS provider. EMS is tier-0 ONLY (8088/8086): on
; those machines a hardware bank-switched RAM board is the sole path past 640 KB
; and bank-switching is best-in-class (see docs/EMS_DESIGN.md). 286+ gets XMS, so
; this module is 8086-form and never built into the tier-1/2 blobs.
;
; int67_handler owns INT 67h: it marshals the client registers into g_regs67,
; runs the C dispatcher (ems_dispatch) on a private stack, copies results back,
; and IRETs. Mirrors xmmeng.asm's .d16 path, but IRET (not RETF) since clients
; reach EMS via INT 67h.
;
; Resident PRESENTATION lives in the low stub, not here: a -dEMS build names the
; driver header "EMMXXXX0" and hooks INT 67h to the stub's ems_entry_tramp, which
; far-jmps to the engine's fixed offset-8 entry (xmmeng.asm: ems_eng_entry ->
; int67_handler). So the canonical probe (vector -> name at [seg:000Ah]) succeeds
; with no device chaining and no link-map offsets. See xmmx86.asm `ems_wire`.
;
; The handle/page manager (ems_core.c) + the marshalling (ems_dispatch) are the
; host-tested spec (test_ems.c / test_ems_disp.c); this file is the thin,
; target-only wrapper (assemble-checked in host_test.sh, like the movers).
;============================================================================
        bits 16
        cpu  8086                       ; tier-0 only: enforce 8086-safe codegen

        segment _TEXT  public class=CODE  use16
        segment _DATA  public class=DATA  use16
        segment _BSS   public class=BSS   use16
        group DGROUP _TEXT _DATA _BSS

        segment _TEXT

        extern ems_dispatch_            ; void ems_dispatch(ems_regs_t *r)

;----------------------------------------------------------------------------
; INT 67h handler (8086-safe, reentrant up to 3 deep across both SS==CS and
; SS!=CS under MS-DOS STACKS=9,128 or TSR private stacks).
;----------------------------------------------------------------------------
        global  int67_handler
int67_handler:
        ; CPU entered with IF=0 and [IP][CS][FLAGS] on caller stack.
        cli
        cld                             ; Watcom C ABI requires DF=0
        push    ax                      ; [bp+4] caller AX
        push    bx                      ; [bp+2] caller BX
        push    bp                      ; [bp+0] caller BP
        mov     bp, sp
        mov     ax, ss                  ; AX = caller SS
        xor     bx, bx
        mov     bl, [cs:g_ems_nest]
        cmp     bl, 3
        jae     .busy
        inc     byte [cs:g_ems_nest]
        shl     bx, 1
        mov     bx, [cs:ems_slot_sp+bx] ; disjoint 384-byte stack slot
        push    cs
        pop     ss
        mov     sp, bx
        push    ax                      ; [frame+18] caller SS
        push    bp                      ; [frame+16] caller SP
        push    es                      ; [frame+14] ems_regs_t.es
        push    ds                      ; [frame+12] ems_regs_t.ds
        mov     ds, ax                  ; DS:BP -> caller [BP][BX][AX][IP][CS][FLAGS]
        push    di                      ; [frame+10] ems_regs_t.di
        push    si                      ; [frame+8]  ems_regs_t.si
        push    dx                      ; [frame+6]  ems_regs_t.dx
        push    cx                      ; [frame+4]  ems_regs_t.cx
        push    word [ds:bp+2]          ; [frame+2]  ems_regs_t.bx (explicit DS:!)
        push    word [ds:bp+4]          ; [frame+0]  ems_regs_t.ax
        mov     dx, [ds:bp+10]          ; caller FLAGS from INT frame
        mov     ax, [ds:bp+4]           ; caller AX (check AH == 57h Move/Exchange)
        mov     bp, [ds:bp+0]           ; restore caller BP
        mov     bx, cs
        mov     ds, bx
        mov     es, bx
        ; Keep IF=0 for all short EMS metadata/map calls so handle/page/window
        ; state + hardware OUT stay strictly atomic (H1). Re-enable IF only for
        ; long fn 57h Move/Exchange (which brackets each 512 B chunk under CLI).
        cmp     ah, 57h
        jne     .nosti
        test    dh, 02h                 ; re-enable IF only if caller had IF=1
        jz      .nosti
        sti
.nosti:
        mov     ax, sp                  ; &ems_regs_t on ems_stack (SS=DS=CS)
        call    ems_dispatch_

        cli
        dec     byte [g_ems_nest]       ; DS == CS
        mov     bp, sp
        mov     es, [bp+18]             ; caller SS
        mov     di, [bp+16]             ; caller SP -> [orig_BP][BX][AX][IP][CS][FLAGS]
        mov     ax, [bp+0]              ; result AX
        mov     [es:di+4], ax
        mov     ax, [bp+2]              ; result BX
        mov     [es:di+2], ax
        mov     cx, [bp+4]              ; result CX
        mov     dx, [bp+6]              ; result DX
        mov     si, [bp+8]              ; result SI
        mov     ax, [bp+10]             ; result DI (stashed until after SS:SP restore)
        mov     ds, [bp+12]             ; result DS
        mov     bx, [bp+14]             ; result ES (stashed until after SS:SP restore)
        push    es
        pop     ss
        mov     sp, di
        mov     di, ax
        mov     es, bx
        pop     bp
        pop     bx
        pop     ax
        iret
.busy:
        pop     bp
        pop     bx
        pop     ax
        mov     ah, 80h                 ; EMS_ERR_INTERNAL (max nesting reached)
        iret

        global  ems_stack_top
        segment _DATA
        align   2
ems_slot_sp     dw ems_stack + 1152, ems_stack + 768, ems_stack + 384

;----------------------------------------------------------------------------
; Engine BSS (shared _BSS segment; zeroed by the engine's one-time init)
;----------------------------------------------------------------------------
        segment _BSS
        alignb 2
g_ems_nest:     resb 1                  ; active INT 67h nesting depth (0..3)
                resb 1
ems_stack:      resb 1152               ; 3 disjoint 384-byte reentrant slots (MR5)
ems_stack_top:
