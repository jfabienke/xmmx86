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
%ifndef XMM_TIER
%define XMM_TIER 2                      ; build tier (#77); default full
%endif
%if XMM_TIER >= 2
        cpu 386                         ; tier 2: permits the 386-only 32-bit
                                        ; super-fn marshalling (#70); only the
                                        ; g_is386-gated .d32 arm executes 386 ops
%else
        cpu 8086                        ; tier 0/1: enforce 8086-safe codegen
                                        ; (no super-fns; the .d32 arm is omitted)
%endif

        segment _TEXT  public class=CODE  use16
        segment _ITEXT public class=ITEXT use16
        segment _DATA  public class=DATA  use16
        segment _BSS   public class=BSS   use16
        group DGROUP _TEXT _ITEXT _DATA _BSS

        segment _TEXT

        extern xms_dispatch_            ; void xms_dispatch(xms_regs_t *r)
%if XMM_TIER >= 2
        extern xms_dispatch32_          ; void xms_dispatch32(xms_regs32_t *r)  (386+ super-fns)
%endif
        extern xms_driver_init_         ; int  xms_driver_init(unsigned hmamin, unsigned nh)
        extern xms_umb_init_            ; int  xms_umb_init(const xms_umb_region_t*, int)  (#74)
        extern _edata                   ; start of engine BSS (0xC000-based)
        extern _end                     ; end   of engine BSS
%ifdef EMS
        extern int67_handler            ; EMS INT 67h handler (ems67.asm, tier 0 only)
%endif

;----------------------------------------------------------------------------
; Entry at the blob base (0xC000): the low A20 trampoline far-jmps here.
; A fixed 8-byte header so the stub can hand us boot params by offset (an ABI,
; like eng_entry@0): [jmp near (3)][pad (1)][boot UMB region: seg, paras (4)].
; With EMS (tier 0), a second fixed far-entry lands at offset 8: the low stub's
; INT 67h trampoline far-jmps to engine:8, which jmps to int67_handler. Offset 8
; is the ABI the stub's ENG_EMS_ENTRY constant relies on -- keep the boot header
; exactly 4 bytes so this stays put.
;----------------------------------------------------------------------------
eng_base:
        jmp     xms_entry               ; offset 0 (NASM may emit a 2- or 3-byte jmp)
        align   4                       ; force the boot header to offset 4 regardless
boot_umb_seg    dw 0                    ; offset 4: claimable UMB region seg (0 = none) (#74)
boot_umb_para   dw 0                    ; offset 6: UMB region size in paragraphs
%ifdef EMS
ems_eng_entry:                          ; offset 8: fixed EMS far-entry target
        jmp     int67_handler           ;   (stub INT 67h trampoline jmps here)
%endif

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

        ; --- seed the UMB pool from the claimable region the stub left in the boot
        ;     header (#74). boot_umb_seg/para (offset 4/6) form a valid
        ;     xms_umb_region_t {seg,size_para}; pass &boot_umb_seg, n=1. DS=CS here. ---
        cmp     word [cs:boot_umb_para], 0
        je      .noumb
        mov     ax, boot_umb_seg        ; &region (near; DS=engine seg)
        mov     dx, 1                   ; one region
        call    xms_umb_init_
.noumb:

%if XMM_TIER >= 2
        ; --- detect 386+ once (8086-safe FLAGS probe); gates the 32-bit super-fns.
        ; 8086/88: FLAGS bits 12-15 stuck high. 286 (real mode): stuck low. 386+:
        ; bits 12-15 are writable. ax/cx are saved (pushed above), so clobber freely. #70
        pushf
        pop     ax
        mov     cx, ax                  ; cx = original FLAGS
        and     ax, 0FFFh               ; clear bits 12-15 ...
        push    ax
        popf                            ; ... and load them
        pushf
        pop     ax
        and     ax, 0F000h
        cmp     ax, 0F000h              ; still set? -> 8086/88 (not 386)
        je      .cpudone
        mov     ax, cx
        or      ax, 0F000h              ; try to set bits 12-15 ...
        push    ax
        popf
        pushf
        pop     ax
        and     ax, 0F000h
        jz      .cpudone                ; forced to 0 -> 286 (not 386)
        mov     byte [cs:g_is386], 1    ; bits writable -> 386+
.cpudone:
        push    cx
        popf                            ; restore original FLAGS
%endif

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
%if XMM_TIER >= 2
        ; 386+ super-function gate (#70): route 88h/89h/8Eh/8Fh to the 32-bit
        ; path. Every other AH (and any non-386) falls through to the 16-bit path.
        cmp     byte [cs:g_is386], 0
        je      .d16
        cmp     ah, 88h
        je      .d32
        cmp     ah, 89h
        je      .d32
        cmp     ah, 8Eh
        je      .d32
        cmp     ah, 8Fh
        je      .d32
%endif
.d16:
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

%if XMM_TIER >= 2
;----------------------------------------------------------------------------
; 32-bit super-function path (#70, 386+ only): marshal the full EAX/EBX/ECX/EDX
; into g_eregs, run xms_dispatch32 on the private stack, restore the wide regs.
; Reached only when g_is386 && AH in {88,89,8E,8F}; the 16-bit path is untouched.
; (Only 4 stores + 4 loads here use 386 operand-size ops; everything else is
; 8086-form. The C side is plain 8086 code over the in-memory register block.)
;----------------------------------------------------------------------------
.d32:
        mov     [cs:g_eregs+0], eax     ; capture client EAX/EBX/ECX/EDX (still live)
        mov     [cs:g_eregs+4], ebx
        mov     [cs:g_eregs+8], ecx
        mov     [cs:g_eregs+12], edx
        push    ds                      ; preserve caller DS/ES across the C call
        push    es
        mov     [cs:save_ss], ss
        mov     [cs:save_sp], sp
        mov     ax, cs                  ; = 0xFFFF (HMA)
        cli
        mov     ss, ax
        mov     sp, drv_stack_top
        sti
        mov     ds, ax
        mov     es, ax
        mov     ax, g_eregs             ; &g_eregs (near) -> AX (register calling)
        call    xms_dispatch32_
        cli
        mov     ss, [cs:save_ss]
        mov     sp, [cs:save_sp]
        sti
        pop     es                      ; restore caller ES
        pop     ds                      ; restore caller DS
        mov     eax, [cs:g_eregs+0]     ; return the wide results
        mov     ebx, [cs:g_eregs+4]
        mov     ecx, [cs:g_eregs+8]
        mov     edx, [cs:g_eregs+12]
        retf
%endif

;----------------------------------------------------------------------------
; Initialised DATA (copied with the blob; survives the BSS-zero)
;----------------------------------------------------------------------------
        segment _DATA
g_inited        db 0                    ; 0 until the first XMS call inits the engine
%if XMM_TIER >= 2
g_is386         db 0                    ; 1 iff CPU is 386+ (gates the 32-bit super-fns, #70)
%endif

;----------------------------------------------------------------------------
; Engine BSS (0xC000-based; zeroed by the one-time init)
;----------------------------------------------------------------------------
        segment _BSS
        alignb 2
g_regs:         resw 8                  ; xms_regs_t: ax,bx,cx,dx,si,di,ds,es
%if XMM_TIER >= 2
g_eregs:        resd 4                  ; xms_regs32_t: eax,ebx,ecx,edx (386+ super-fns, #70)
%endif
save_ss:        resw 1
save_sp:        resw 1
drv_stack:      resb 1024
drv_stack_top:
