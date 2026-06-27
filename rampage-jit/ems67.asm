;============================================================================
; ems67.asm - INT 67h trampoline + EMMXXXX0 device header (tier-0 / 8088)
;
; The resident asm side of the EMS provider. EMS is tier-0 ONLY (8088/8086):
; on those machines a hardware bank-switched RAM board is the sole path past
; 640 KB and bank-switching is best-in-class (see docs/EMS_DESIGN.md). 286+
; gets XMS instead, so this whole module is 8086-form and never built into the
; tier-1/2 blobs.
;
; Two pieces:
;   1. int67_handler - owns INT 67h. Marshals the client registers into
;      g_regs67, runs the C dispatcher (ems_dispatch) on a private stack, copies
;      results back, IRETs. Mirrors xmmeng.asm's .d16 path exactly, but as an
;      interrupt handler (IRET, not RETF) since clients reach EMS via INT 67h.
;   2. EMMXXXX0 device header - the named character device EMS clients probe for.
;      The canonical EMS presence test reads the INT 67h vector, then the 8-byte
;      name at [segment:000Ah] of the header at the vector's segment base. INIT
;      (a later increment) places this header at the engine segment base, chains
;      it after XMSXXXX0, points INT 67h here, and seeds ems_backend_set/ems_init.
;
; The handle/page manager (ems_core.c) + the register marshalling (ems_dispatch)
; are the host-tested spec (test_ems.c / test_ems_disp.c); this file is the thin,
; target-only resident wrapper (assemble-checked in host_test.sh, like the movers).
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
; EMMXXXX0 character-device header. INIT chains it after the XMSXXXX0 header
; (that header's `next` field is patched to point here) so one driver presents
; both managers. `next` stays -1 here until INIT links or terminates the chain.
;----------------------------------------------------------------------------
        global  ems_header
ems_header:
        dd      -1                      ; next device (INIT patches: chain or end)
        dw      0C000h                  ; attrs: char device (bit15) + IOCTL (bit14)
        dw      ems_strategy
        dw      ems_interrupt
        db      'EMMXXXX0'              ; name EMS clients match at [seg:000Ah]

ems_rh_off  dw  0                       ; request-header pointer (strategy -> interrupt)
ems_rh_seg  dw  0

;----------------------------------------------------------------------------
; DOS device strategy/interrupt entries. A memory manager performs no real
; device I/O -- the named, present device is what EMS clients probe for. The
; strategy call stashes the request-header far pointer; the interrupt call acks
; it (status = done). The IOCTL-read path that hands back the INT 67h entry
; point is added with the INIT wiring; the bare ack keeps INIT/driver-load happy.
;----------------------------------------------------------------------------
ems_strategy:
        mov     [cs:ems_rh_off], bx
        mov     [cs:ems_rh_seg], es
        retf

ems_interrupt:
        push    bx
        push    es
        les     bx, [cs:ems_rh_off]
        mov     word [es:bx+3], 0100h   ; request status = done (bit 8)
        pop     es
        pop     bx
        retf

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
