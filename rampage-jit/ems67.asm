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
        mov     [cs:g_regs67+0], ax
        mov     [cs:g_regs67+2], bx
        mov     [cs:g_regs67+4], cx
        mov     [cs:g_regs67+6], dx
        mov     [cs:g_regs67+8], si
        mov     [cs:g_regs67+10], di
        mov     [cs:g_regs67+12], ds
        mov     [cs:g_regs67+14], es

        mov     [cs:ems_save_ss], ss
        mov     [cs:ems_save_sp], sp
        mov     ax, cs                  ; engine segment (= SS = DS = ES)
        cli
        mov     ss, ax
        mov     sp, ems_stack_top
        sti
        mov     ds, ax
        mov     es, ax

        mov     ax, g_regs67            ; &g_regs67 (near) -> AX (watcall register)
        call    ems_dispatch_

        cli
        mov     ss, [cs:ems_save_ss]
        mov     sp, [cs:ems_save_sp]
        sti

        mov     ax, [cs:g_regs67+0]
        mov     bx, [cs:g_regs67+2]
        mov     cx, [cs:g_regs67+4]
        mov     dx, [cs:g_regs67+6]
        mov     si, [cs:g_regs67+8]
        mov     di, [cs:g_regs67+10]
        mov     es, [cs:g_regs67+14]    ; restore caller ES
        mov     ds, [cs:g_regs67+12]    ; restore caller DS (CS-relative reads above)
        iret

;----------------------------------------------------------------------------
; Engine BSS (shared _BSS segment; zeroed by the engine's one-time init)
;----------------------------------------------------------------------------
        segment _BSS
        alignb 2
g_regs67:       resw 8                  ; ems_regs_t: ax,bx,cx,dx,si,di,ds,es
ems_save_ss:    resw 1
ems_save_sp:    resw 1
ems_stack:      resb 512                ; EMS dispatch is shallow (no recursion)
ems_stack_top:
