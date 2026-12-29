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
%ifdef XMM_CACHE
        extern cache_drive_seed_        ; void cache_drive_seed(unsigned seg, unsigned off, unsigned pin) (xms_emb.c)
        extern cache_peek_c_            ; unsigned int cache_peek_c(unsigned long)     (xms_emb.c)
        extern cache_poke_c_            ; void cache_poke_c(unsigned long, unsigned)   (xms_emb.c)
        extern cache_copy_c_            ; void cache_copy_c(void)  -- bulk g_xfer        (xms_emb.c)
        global cache_peek_thunk_        ; far thunks the caching blob calls back through
        global cache_poke_thunk_
        global cache_copy_thunk_
        global _cseam_peek_fp           ; runtime far ptrs to the thunks (cache_drive_seed reads)
        global _cseam_poke_fp
        global _cseam_copy_fp
%endif
        extern _edata                   ; start of engine BSS (0xC000-based)
        extern _end                     ; end   of engine BSS

;----------------------------------------------------------------------------
; Entry at the blob base (0xC000): the low A20 trampoline far-jmps here.
; A fixed 8-byte header so the stub can hand us boot params by offset (an ABI,
; like eng_entry@0): [jmp near (3)][pad (1)][boot UMB region: seg, paras (4)].
; EMS is no longer an entry here -- it lives in a SEPARATE tier-0 EMS blob
; (ems_head.asm) the stub places only when a board is found, so the XMS engine
; carries no EMS code regardless of the EMS build option.
;----------------------------------------------------------------------------
eng_base:
        jmp     xms_entry               ; offset 0 (NASM may emit a 2- or 3-byte jmp)
        align   4                       ; force the boot header to offset 4 regardless
boot_umb_seg    dw 0                    ; offset 4: claimable UMB region seg (0 = none) (#74)
boot_umb_para   dw 0                    ; offset 6: UMB region size in paragraphs
%ifdef XMM_CACHE
boot_cache_seg  dw 0                    ; offset 8:  placed caching blob seg (0 = none)
boot_cache_off  dw 0                    ; offset 10: placed caching blob base offset
boot_pin_pool   dw 0                    ; offset 12: board-UMA pin (#73): pool page count when
                                        ;            the stub pinned the board's top pages as
                                        ;            its load-high claim (0 = no pin)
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

%ifdef XMM_CACHE
        ; --- RAM-board caching (tier 1/2): if the stub placed a caching blob
        ;     (boot_cache_seg != 0), drive its lazy SEED now that g_xfer is up.
        ;     cache_drive_seed wires the borrowed-mover seam + search window into
        ;     the blob, far-calls SEED to size the board's slow extent, and
        ;     splices it into the EMB free list. With no board the call is skipped
        ;     -- the board-less machine carries only this hook, not the module.
        ;     Still on the engine private stack; DS=CS=engine. ---
        mov     ax, [cs:boot_cache_seg]
        test    ax, ax
        jz      .nocache
        ; build the seam far ptrs to the thunks at runtime (seg = engine CS) --
        ; a compile-time far code pointer is an invalid reloc in the base-0 blob.
        mov     word [cs:_cseam_peek_fp],   cache_peek_thunk_
        mov     [cs:_cseam_peek_fp+2],      cs
        mov     word [cs:_cseam_poke_fp],   cache_poke_thunk_
        mov     [cs:_cseam_poke_fp+2],      cs
        mov     word [cs:_cseam_copy_fp],   cache_copy_thunk_
        mov     [cs:_cseam_copy_fp+2],      cs
        mov     dx, [cs:boot_cache_off]
        mov     bx, [cs:boot_pin_pool]  ; #73: pinned-pool page count (0 = no pin)
        call    cache_drive_seed_       ; cache_drive_seed(seg /*AX*/, off /*DX*/, pin /*BX*/)
.nocache:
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
        ; Reentrant stack-based register marshalling (8086-safe): caller stack
        ; holds [BP][BX][AX][FLAGS]; xms_regs_t + caller SS:SP live on drv_stack,
        ; so an IRQ/TSR re-entering XMS never clobbers a foreground call's frame.
        pushf                           ; [bp+6] caller FLAGS (preserves IF)
        cli
        push    ax                      ; [bp+4] caller AX
        push    bx                      ; [bp+2] caller BX
        push    bp                      ; [bp+0] caller BP
        mov     bp, sp
        mov     ax, ss                  ; AX = caller SS
        mov     bx, cs
        cmp     ax, bx                  ; already on drv_stack (re-entered)?
        je      .d16_onstk
        mov     ss, bx
        cmp     byte [cs:g_nest], 0
        jne     .d16_alt
        mov     sp, drv_stack_top
        jmp     .d16_sw
.d16_alt:
        mov     sp, drv_stack + 512     ; nested entry while SS was on a blob stack
        jmp     .d16_sw
.d16_onstk:
.d16_sw:
        inc     byte [cs:g_nest]
        push    ax                      ; [frame+18] caller SS
        push    bp                      ; [frame+16] caller SP
        push    es                      ; [frame+14] xms_regs_t.es
        push    ds                      ; [frame+12] xms_regs_t.ds
        mov     ds, ax                  ; DS:BP -> caller [BP][BX][AX][FLAGS]
        push    di                      ; [frame+10] xms_regs_t.di
        push    si                      ; [frame+8]  xms_regs_t.si
        push    dx                      ; [frame+6]  xms_regs_t.dx
        push    cx                      ; [frame+4]  xms_regs_t.cx
        push    word [bp+2]             ; [frame+2]  xms_regs_t.bx
        push    word [bp+4]             ; [frame+0]  xms_regs_t.ax
        mov     dx, [bp+6]              ; caller FLAGS
        mov     bp, [bp+0]              ; restore caller BP
        mov     ax, cs
        mov     ds, ax
        mov     es, ax
        test    dh, 02h                 ; re-enable IF only if caller had IF=1
        jz      .d16_nosti
        sti
.d16_nosti:
        mov     ax, sp                  ; &xms_regs_t on drv_stack (SS=DS=CS)
        call    xms_dispatch_

        cli
        dec     byte [cs:g_nest]
        mov     bp, sp
        mov     es, [bp+18]             ; caller SS
        mov     di, [bp+16]             ; caller SP -> [orig_BP][BX][AX][FLAGS]
        mov     ax, [bp+0]              ; result AX
        mov     [es:di+4], ax
        mov     ax, [bp+2]              ; result BX
        mov     [es:di+2], ax
        mov     cx, [bp+4]              ; result CX
        mov     dx, [bp+6]              ; result DX
        mov     si, [bp+8]              ; result SI
        mov     ax, [bp+10]             ; result DI (held in AX until after SS:SP switch)
        mov     ds, [bp+12]             ; result DS
        mov     bx, [bp+14]             ; result ES (held in BX until after SS:SP switch)
        push    es
        pop     ss
        mov     sp, di
        mov     di, ax                  ; result DI
        mov     es, bx                  ; result ES
        pop     bp                      ; orig BP
        pop     bx                      ; result BX
        pop     ax                      ; result AX
        popf                            ; restore caller FLAGS (incl. IF)
        retf

%if XMM_TIER >= 2
;----------------------------------------------------------------------------
; 32-bit super-function path (#70, 386+ only): reentrant stack-based marshal
; of EAX/EBX/ECX/EDX into xms_regs32_t on drv_stack.
;----------------------------------------------------------------------------
.d32:
        pushf                           ; [bp+10] caller FLAGS
        cli
        push    eax                     ; [bp+6]  caller EAX
        push    ebx                     ; [bp+2]  caller EBX
        push    bp                      ; [bp+0]  caller BP
        mov     bp, sp
        mov     ax, ss
        mov     bx, cs
        cmp     ax, bx
        je      .d32_onstk
        mov     ss, bx
        cmp     byte [cs:g_nest], 0
        jne     .d32_alt
        mov     sp, drv_stack_top
        jmp     .d32_sw
.d32_alt:
        mov     sp, drv_stack + 512
        jmp     .d32_sw
.d32_onstk:
.d32_sw:
        inc     byte [cs:g_nest]
        push    ax                      ; [frame+22] caller SS
        push    bp                      ; [frame+20] caller SP
        push    es                      ; [frame+18] caller ES
        push    ds                      ; [frame+16] caller DS
        mov     ds, ax                  ; DS:BP -> caller [BP][EBX][EAX][FLAGS]
        push    edx                     ; [frame+12] xms_regs32_t.edx
        push    ecx                     ; [frame+8]  xms_regs32_t.ecx
        push    dword [bp+2]            ; [frame+4]  xms_regs32_t.ebx
        push    dword [bp+6]            ; [frame+0]  xms_regs32_t.eax
        mov     dx, [bp+10]             ; caller FLAGS
        mov     bp, [bp+0]
        mov     ax, cs
        mov     ds, ax
        mov     es, ax
        test    dh, 02h
        jz      .d32_nosti
        sti
.d32_nosti:
        mov     ax, sp                  ; &xms_regs32_t on drv_stack
        call    xms_dispatch32_

        cli
        dec     byte [cs:g_nest]
        mov     bp, sp
        mov     es, [bp+22]             ; caller SS
        mov     di, [bp+20]             ; caller SP -> [orig_BP][EBX][EAX][FLAGS]
        mov     eax, [bp+0]             ; result EAX
        mov     [es:di+6], eax
        mov     eax, [bp+4]             ; result EBX
        mov     [es:di+2], eax
        mov     ecx, [bp+8]             ; result ECX
        mov     edx, [bp+12]            ; result EDX
        mov     ds, [bp+16]             ; caller DS
        mov     bx, [bp+18]             ; caller ES
        push    es
        pop     ss
        mov     sp, di
        mov     es, bx
        pop     bp
        pop     ebx
        pop     eax
        popf
        retf
%endif

%ifdef XMM_CACHE
;----------------------------------------------------------------------------
; cache_peek_thunk / cache_poke_thunk: far entries the caching blob calls back
; through cfg->peek/poke during its SEED. The blob enters with SS=DS=blob; the
; word bounce (cache_peek_c/poke_c -> g_xfer) is engine C and assumes the
; small-model SS=DS=CS=engine invariant, so switch to a private engine scratch
; stack + DS=CS here, then restore the blob's SS:SP:DS and retf. The arg regs
; (phys in DX:AX, poke val in BX) are untouched by the switch. INIT-time only.
;----------------------------------------------------------------------------
cache_peek_thunk_:                      ; far unsigned int(unsigned long phys)
        mov     [cs:cseam_ss], ss
        mov     [cs:cseam_sp], sp
        mov     [cs:cseam_ds], ds
        cli
        push    cs
        pop     ss
        mov     sp, drv_stack+768       ; reuse the idle drv_stack: thunk takes the
                                        ; bottom 768, leaving the top 256 for the
                                        ; suspended cache_drive_seed frame (~60 B)
        push    cs
        pop     ds
        sti
        call    cache_peek_c_           ; phys in DX:AX -> AX
        cli
        mov     ss, [cs:cseam_ss]
        mov     sp, [cs:cseam_sp]
        mov     ds, [cs:cseam_ds]
        sti
        retf

cache_poke_thunk_:                      ; far void(unsigned long phys, unsigned int val)
        mov     [cs:cseam_ss], ss
        mov     [cs:cseam_sp], sp
        mov     [cs:cseam_ds], ds
        cli
        push    cs
        pop     ss
        mov     sp, drv_stack+768       ; reuse the idle drv_stack: thunk takes the
                                        ; bottom 768, leaving the top 256 for the
                                        ; suspended cache_drive_seed frame (~60 B)
        push    cs
        pop     ds
        sti
        call    cache_poke_c_           ; phys in DX:AX, val in BX
        cli
        mov     ss, [cs:cseam_ss]
        mov     sp, [cs:cseam_sp]
        mov     ds, [cs:cseam_ds]
        sti
        retf

;----------------------------------------------------------------------------
; cache_copy_thunk: the bulk-copy seam the SEED-time latency probe calls (no
; args -- the copy params ride the cfg struct). Unlike peek/poke this is
; IF-PRESERVING: the probe times its g_xfer copies under interrupts-off (cli) to
; keep the BIOS tick from jittering the PIT count, so the thunk must NOT force
; sti. pushf is saved on the caller (blob) stack before the switch and popf'd
; after restoring it, so the caller's IF (cli during timing) is preserved.
;----------------------------------------------------------------------------
cache_copy_thunk_:                      ; far void(void)
        pushf                           ; save caller IF on the blob stack first
        mov     [cs:cseam_ss], ss
        mov     [cs:cseam_sp], sp       ; sp now points at the saved flags
        mov     [cs:cseam_ds], ds
        cli
        push    cs
        pop     ss
        mov     sp, drv_stack+768
        push    cs
        pop     ds
        call    cache_copy_c_           ; void: copies cfg->bench_* via g_xfer
        cli                             ; the mover may have restored IF; force off for the switch
        mov     ss, [cs:cseam_ss]
        mov     sp, [cs:cseam_sp]
        mov     ds, [cs:cseam_ds]
        popf                            ; restore the caller's IF (cli during timing)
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
g_nest:         resb 1                  ; active XMS dispatch nesting depth
                resb 1
save_ss:        resw 1                  ; one-time INIT stack save only
save_sp:        resw 1
drv_stack:      resb 1024
drv_stack_top:
%ifdef XMM_CACHE
_cseam_peek_fp: resd 1                  ; runtime far ptr to cache_peek_thunk (built in hook)
_cseam_poke_fp: resd 1                  ; runtime far ptr to cache_poke_thunk
_cseam_copy_fp: resd 1                  ; runtime far ptr to cache_copy_thunk
cseam_ss:       resw 1                  ; blob SS:SP:DS saved across the mover thunks
cseam_sp:       resw 1
cseam_ds:       resw 1
%endif
