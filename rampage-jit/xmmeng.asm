;============================================================================
; xmmeng.asm - XMMx86 relocatable engine side (#67)
;
; This + the C engine (xms_core/...) + the movers are linked into a base-0
; raw-bin blob (wlink ORDER CLNAME CODE ...), so every absolute reference is
; 0-based. The low stub (xmmx86.asm) places the engine one of two ways:
;   - UMB (load-high): copy the blob to UMB:0 -- offset 0, NO relocation.
;   - low fallback:    relocate the blob in place via the reloc table, run low.
; Either way clients reach the engine through the resident far trampoline.
;
; One far entry sits at the blob base (offset 0):
;   xms_entry  - client XMS calls
;
; The engine is initialised LAZILY on the first XMS call (xms_driver_init runs
; in normal runtime context, NOT during CONFIG.SYS device load -- a boot-time
; init hangs the kernel, exactly as the #64/#66 boot context did). g_inited
; lives in the blob's initialised DATA (copied as 0), so it survives the
; BSS-zero and reliably gates the one-time init.
;============================================================================
        bits 16
        cpu 286

        segment _TEXT  public class=CODE  use16
        segment _ITEXT public class=ITEXT use16
        segment _DATA  public class=DATA  use16
        segment _BSS   public class=BSS   use16
        group DGROUP _TEXT _ITEXT _DATA _BSS

        segment _TEXT

        extern xms_dispatch_            ; void xms_dispatch(xms_regs_t *r)
        extern xms_driver_init_         ; int  xms_driver_init(unsigned hmamin, unsigned nh)
        extern _edata                   ; start of engine BSS (0xC000-based)
        extern _end                     ; end   of engine BSS

;----------------------------------------------------------------------------
; Entry at the blob base (0xC000): the low A20 trampoline far-jmps here.
;----------------------------------------------------------------------------
eng_base:
        jmp     xms_entry               ; 0xC000

;----------------------------------------------------------------------------
; xms_entry: far-jmp'd here by the low A20 trampoline (the client far-called
; the trampoline, so the client's return frame is on top). On the first call,
; run the one-time engine init in the HMA (post-boot). Then marshal registers
; into g_regs, switch to the engine's private stack (SS=DS=ES=CS=0xFFFF), call
; the C dispatcher, restore the caller's DS/ES/SS:SP + result regs, retf.
;----------------------------------------------------------------------------
xms_entry:
        cmp     byte [cs:g_inited], 0
        jne     .ready

        ; --- one-time init (first XMS call): preserve the client regs across it ---
        ; PUSHA/POPA are 186+; the engine entry runs on every XMS call and must
        ; not fault on a real 8088 (no #UD trap). Save the GP regs the 8086-safe
        ; way -- the saved frame is bracketing-only, never read positionally. #69
        pushf
        push    ax
        push    cx
        push    dx
        push    bx
        push    bp
        push    si
        push    di
        push    ds
        push    es
        ; zero the engine BSS [_edata, _end) (ES=CS=0xFFFF; not present in the blob)
        mov     ax, cs
        mov     es, ax
        mov     di, _edata
        mov     cx, _end
        sub     cx, di
        xor     al, al
        cld
        rep     stosb
        ; init the managers on the engine private stack (small-model C needs SS=DS)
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
        mov     byte [cs:g_inited], 1
        pop     es
        pop     ds
        pop     di
        pop     si
        pop     bp
        pop     bx
        pop     dx
        pop     cx
        pop     ax
        popf

.ready:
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
        mov     ax, cs                  ; = 0xFFFF (HMA)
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
        mov     es, [cs:g_regs+14]      ; restore caller ES
        mov     ds, [cs:g_regs+12]      ; restore caller DS (reads above used CS:)
        retf

;----------------------------------------------------------------------------
; Initialised DATA (copied with the blob; survives the BSS-zero)
;----------------------------------------------------------------------------
        segment _DATA
g_inited        db 0                    ; 0 until the first XMS call inits the engine

;----------------------------------------------------------------------------
; Engine BSS (0xC000-based; zeroed by the one-time init)
;----------------------------------------------------------------------------
        segment _BSS
        alignb 2
g_regs:         resw 8                  ; xms_regs_t: ax,bx,cx,dx,si,di,ds,es
save_ss:        resw 1
save_sp:        resw 1
drv_stack:      resb 1024
drv_stack_top:
