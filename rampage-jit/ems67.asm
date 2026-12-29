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
        segment _BSS   public class=BSS   use16
        group DGROUP _TEXT _BSS

        segment _TEXT

        extern ems_dispatch_            ; void ems_dispatch(ems_regs_t *r)

;----------------------------------------------------------------------------
; INT 67h handler. The client issued INT 67h with AH = function and inputs in
; AL/BX/DX; on return AH carries the EMM status and AL/BX/DX the results. We
; marshal the live registers into g_regs67, run the C dispatcher on the engine's
; private stack (small-model C needs SS=DS=engine segment), copy the updated
; block back over the client registers, and IRET (which restores only FLAGS/CS/IP,
; leaving our AX/BX/CX/DX/SI/DI/DS/ES edits in place for the caller).
;
; 8086-safe (no PUSHA/POPA, no #UD trap on a real 8088). The engine is already
; resident; the EMS state shares its data segment. CS here is the engine segment
; (UMB or low fallback -- there is no HMA on tier 0).
;----------------------------------------------------------------------------
        global  int67_handler
int67_handler:
        ; Reentrant stack-based INT 67h marshalling (8086-safe):
        ; CPU entered with IF=0 and [IP][CS][FLAGS] on caller stack.
        ; Push [AX][BX][BP] on caller stack; build ems_regs_t on ems_stack.
        cli
        push    ax                      ; [bp+4] caller AX
        push    bx                      ; [bp+2] caller BX
        push    bp                      ; [bp+0] caller BP
        mov     bp, sp
        mov     ax, ss                  ; AX = caller SS
        mov     bx, cs
        cmp     ax, bx                  ; re-entered while already on ems_stack?
        je      .onstk
        mov     ss, bx
        mov     sp, ems_stack_top
.onstk:
        push    ax                      ; [frame+18] caller SS
        push    bp                      ; [frame+16] caller SP
        push    es                      ; [frame+14] ems_regs_t.es
        push    ds                      ; [frame+12] ems_regs_t.ds
        mov     ds, ax                  ; DS:BP -> caller [BP][BX][AX][IP][CS][FLAGS]
        push    di                      ; [frame+10] ems_regs_t.di
        push    si                      ; [frame+8]  ems_regs_t.si
        push    dx                      ; [frame+6]  ems_regs_t.dx
        push    cx                      ; [frame+4]  ems_regs_t.cx
        push    word [bp+2]             ; [frame+2]  ems_regs_t.bx
        push    word [bp+4]             ; [frame+0]  ems_regs_t.ax
        mov     dx, [bp+10]             ; caller FLAGS from INT frame
        mov     bp, [bp+0]              ; restore caller BP
        mov     ax, cs
        mov     ds, ax
        mov     es, ax
        test    dh, 02h                 ; re-enable IF only if caller had IF=1
        jz      .nosti
        sti
.nosti:
        mov     ax, sp                  ; &ems_regs_t on ems_stack (SS=DS=CS)
        call    ems_dispatch_

        cli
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

;----------------------------------------------------------------------------
; Engine BSS (shared _BSS segment; zeroed by the engine's one-time init)
;----------------------------------------------------------------------------
        segment _BSS
        alignb 2
ems_stack:      resb 768                ; reentrant EMS dispatch stack
ems_stack_top:
