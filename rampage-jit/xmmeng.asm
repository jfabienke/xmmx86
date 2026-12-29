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
%if XMM_TIER >= 1
        extern ext_mem_set_boot_kb_     ; void ext_mem_set_boot_kb(unsigned kb, int valid)
%endif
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
boot_umb_seg    dw 0                    ; offset 4:  claimable UMB region seg (0 = none) (#74)
boot_umb_para   dw 0                    ; offset 6:  UMB region size in paragraphs
boot_ext_kb     dw 0                    ; offset 8:  INT 15h AH=88h KB captured on 1st non-Version call
boot_ext_valid  dw 0                    ; offset 10: 1 iff boot_ext_kb is valid (0 = cold)
boot_recl_kb    dw 0                    ; offset 12: immutable REMP384/OPTi deduction (set at INIT)
%ifdef XMM_CACHE
boot_cache_seg  dw 0                    ; offset 14: placed caching blob seg (0 = none)
boot_cache_off  dw 0                    ; offset 16: placed caching blob base offset
boot_pin_pool   dw 0                    ; offset 18: board-UMA pin (#73): pool page count when
                                        ;            the stub pinned the board's top pages as
                                        ;            its load-high claim (0 = no pin)
%endif

;----------------------------------------------------------------------------
; xms_entry: far-jmp'd here by the low A20 trampoline (the client far-called
; the trampoline, so the client's return frame is on top). On the first call,
; run the one-time engine init (post-boot). Then marshal registers on a
; per-nesting-depth disjoint stack slot, call the C dispatcher, restore the
; caller's registers/FLAGS, and retf.
;----------------------------------------------------------------------------
xms_entry:
        cmp     byte [cs:g_inited], 1
        je      .ready

        ; XMS 3.0 (CR5): Get XMS Version (AH=00h) MUST NOT initialize the engine,
        ; hook INT 15h, or claim extended memory/DMA/CACHE before first real use!
        ; If g_inited == 2 (init running with IVT 15h already hooked!), read the
        ; already-captured boot_ext_kb instead of calling hooked INT 15h/88h!
        test    ah, ah
        jnz     .need_init
        pushf                           ; preserve caller IF/DF
        xor     dx, dx                  ; tier 0: no HMA
%if XMM_TIER >= 1
        cmp     word [cs:boot_ext_valid], 0
        je      .v_cold
        ; Capture already ran (e.g. nested AH=00h during g_inited==2): use boot_ext_kb!
        cmp     word [cs:boot_ext_kb], 64
        jb      .v_setret
        mov     dx, 1
        jmp     short .v_setret
.v_cold:
        ; Genuinely cold before first non-Version call: query live INT 15h/88h
        ; preserving ALL caller registers (full 32-bit EAX..EBP upper halves on
        ; tier 2 so firmware can never corrupt ECX/ESI/EDI/EBP or EAX/EBX/EDX
        ; high words - CR5!).
%if XMM_TIER >= 2
        push    eax                     ; [bp+28]
        push    ebx                     ; [bp+24]
        push    ecx                     ; [bp+20]
        push    edx                     ; [bp+16]
        push    esi                     ; [bp+12]
        push    edi                     ; [bp+8]
        push    ebp                     ; [bp+4]
%else
        push    cx
        push    si
        push    di
        push    bp
%endif
        push    ds                      ; [bp+2]
        push    es                      ; [bp+0]
        mov     ah, 88h
        clc
        int     15h
        jnc     .v_got
        ; CF=1: CMOS fallback 0x17/0x18 under CLI
        pushf
        cli
        mov     al, 17h
        out     70h, al
        in      al, 71h
        mov     ah, al
        mov     al, 18h
        out     70h, al
        in      al, 71h
        xchg    al, ah
        popf
.v_got:
        ; Revalidate boot_ext_valid AFTER INT 15h (CR5 race fix!): if an
        ; interrupting first non-Version call hooked INT 15h right before or
        ; after our INT 15h, boot_ext_valid is now 1 and boot_ext_kb holds the
        ; authoritative post-deduction size!
        cmp     word [cs:boot_ext_valid], 0
        je      .v_deduct
        mov     ax, [cs:boot_ext_kb]
        jmp     short .v_chk
.v_deduct:
        mov     cx, [cs:boot_recl_kb]   ; immutable deduction (never overloaded!)
        cmp     ax, cx
        jae     .v_sub
        xor     ax, ax
        jmp     short .v_chk
.v_sub:
        sub     ax, cx
.v_chk:
        xor     dx, dx
        cmp     ax, 64
        jb      .v_pop
        mov     dx, 1
.v_pop:
%if XMM_TIER >= 2
        mov     bp, sp
        mov     word [ss:bp+28], 0300h  ; low AX=0300h, EAX[31:16] preserved
        mov     word [ss:bp+24], 0301h  ; low BX=0301h, EBX[31:16] preserved
        mov     [ss:bp+16], dx          ; low DX=0/1,   EDX[31:16] preserved
        pop     es
        pop     ds
        pop     ebp
        pop     edi
        pop     esi
        pop     edx
        pop     ecx
        pop     ebx
        pop     eax
        popf
        retf
%else
        pop     es
        pop     ds
        pop     bp
        pop     di
        pop     si
        pop     cx
%endif
.v_setret:
%endif
        mov     ax, 0300h               ; XMS_VERSION_BCD (set AFTER firmware call)
        mov     bx, 0301h               ; XMS_INTERNAL_REV (set AFTER firmware call)
        popf
        retf
.need_init:

        ; --- one-time init (first non-Version XMS call): atomic 0 -> 2 -> 1 under CLI ---
        pushf
        cli
        cld
        cmp     byte [cs:g_inited], 1
        je      .init_race_ready
        cmp     byte [cs:g_inited], 0
        je      .init_go
        ; g_inited == 2: IRQ/TSR re-entered XMS while one-time init is running
        popf
        xor     ax, ax
        mov     bl, 80h                 ; XMS_ERR_NOT_IMPL / busy during init
        retf
.init_race_ready:
        popf
        jmp     .ready
.init_go:
        mov     byte [cs:g_inited], 2   ; lock out concurrent re-init before BSS zero
        ; Preserve full 32-bit GP regs on tier 2 (XMS 3.0 super-fns AH=89h/8Fh
        ; pass 32-bit EDX/EBX on the very first call - CR5); 8086-safe on tier 0/1.
%if XMM_TIER >= 2
        push    eax
        push    ecx
        push    edx
        push    ebx
        push    ebp
        push    esi
        push    edi
%else
        push    ax
        push    cx
        push    dx
        push    bx
        push    bp
        push    si
        push    di
%endif
        push    ds
        push    es
        ; zero the engine BSS [_edata, _end) (ES=CS; not present in the blob)
        mov     ax, cs
        mov     es, ax
        mov     di, _edata
        mov     cx, _end
        sub     cx, di
        xor     al, al
        cld
        rep     stosb
        ; Reserve slot 0 for init so any IRQ re-entry cannot collide with slot 0.
        mov     byte [cs:g_nest], 1
        ; init the managers on the engine private stack (small-model C needs SS=DS)
        mov     [cs:save_ss], ss
        mov     [cs:save_sp], sp
        mov     bp, sp
%if XMM_TIER >= 2
        mov     dx, [bp+32]             ; saved caller FLAGS above 7x4 + 2x2 = 32 bytes
%else
        mov     dx, [bp+18]             ; saved caller FLAGS above 9x2 = 18 bytes
%endif
        mov     ax, cs
        mov     ss, ax
        mov     sp, drv_stack_top
        mov     ds, ax
        mov     es, ax
        test    dh, 02h                 ; re-enable IF only if caller had IF=1
        jz      .init_nosti
        sti
.init_nosti:
%if XMM_TIER >= 1
        ; Pass the boot-time INT 15h AH=88h capture (minus any REMP384 teardown)
        ; into ext_mem.c BEFORE xms_driver_init queries ext_mem_size_kb().
        mov     ax, [boot_ext_kb]
        mov     dx, [boot_ext_valid]
        call    ext_mem_set_boot_kb_
%endif
        xor     ax, ax                  ; xms_driver_init(0 /*hmamin*/, 32 /*nh*/)
        mov     dx, 32
        call    xms_driver_init_
        test    ax, ax
        jz      .init_fail              ; HR3: propagate A20 restore / VDISK-A20 failure!

        ; --- seed the UMB pool from the claimable region the stub left in the boot
        ;     header (#74). boot_umb_seg/para (offset 4/6) form a valid
        ;     xms_umb_region_t {seg,size_para}; pass &boot_umb_seg, n=1. DS=CS here. ---
        cmp     word [boot_umb_para], 0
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
        mov     byte [g_is386], 1       ; bits writable -> 386+
.cpudone:
        push    cx
        popf                            ; restore original FLAGS
%endif

%ifdef XMM_CACHE
        ; --- RAM-board caching (tier 1/2): if the stub placed a caching blob
        ;     (boot_cache_seg != 0), drive its lazy SEED now that g_xfer is up. ---
        mov     ax, [boot_cache_seg]
        test    ax, ax
        jz      .nocache
        ; build the seam far ptrs to the thunks at runtime (seg = engine CS) --
        ; a compile-time far code pointer is an invalid reloc in the base-0 blob.
        mov     word [_cseam_peek_fp],   cache_peek_thunk_
        mov     [_cseam_peek_fp+2],      cs
        mov     word [_cseam_poke_fp],   cache_poke_thunk_
        mov     [_cseam_poke_fp+2],      cs
        mov     word [_cseam_copy_fp],   cache_copy_thunk_
        mov     [_cseam_copy_fp+2],      cs
        mov     dx, [boot_cache_off]
        mov     bx, [boot_pin_pool]     ; #73: pinned-pool page count (0 = no pin)
        call    cache_drive_seed_       ; -> AX = 1 ok, 0 = A20 restore failure (HR3)
        test    ax, ax
        jz      .init_fail
.nocache:
%endif

        cli
        mov     byte [g_nest], 0        ; DS == CS (never CS: write after LOADALL!)
        mov     byte [g_inited], 1
        mov     ss, [save_ss]
        mov     sp, [save_sp]
        pop     es
        pop     ds
%if XMM_TIER >= 2
        pop     edi
        pop     esi
        pop     ebp
        pop     ebx
        pop     edx
        pop     ecx
        pop     eax
%else
        pop     di
        pop     si
        pop     bp
        pop     bx
        pop     dx
        pop     cx
        pop     ax
%endif
        popf                            ; restores caller IF/DF/FLAGS
        jmp     short .ready

.init_fail:
        ; HR3: xms_driver_init() failed (e.g. A20 restore failure) -- leave
        ; g_inited = 0 and return XMS_ERR_A20 (0x82) directly to the caller!
        cli
        mov     byte [g_nest], 0
        mov     byte [g_inited], 0
        mov     ss, [save_ss]
        mov     sp, [save_sp]
        pop     es
        pop     ds
%if XMM_TIER >= 2
        pop     edi
        pop     esi
        pop     ebp
        pop     ebx
        pop     edx
        pop     ecx
        pop     eax
%else
        pop     di
        pop     si
        pop     bp
        pop     bx
        pop     dx
        pop     cx
        pop     ax
%endif
        popf
%if XMM_TIER >= 2
        xor     eax, eax
%else
        xor     ax, ax
%endif
        mov     bl, 82h                 ; XMS_ERR_A20
        retf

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
        ; Reentrant stack-based register marshalling (8086-safe): each nesting
        ; depth 0..3 claims its own disjoint 384-byte stack slot (slot_sp[depth]),
        ; so nested IRQs/TSRs work identically whether SS == CS or SS != CS
        ; (e.g. default MS-DOS STACKS=9,128).
        pushf                           ; [bp+6] caller FLAGS (preserves IF & DF)
        cli
        cld                             ; Watcom C ABI requires DF=0
        push    ax                      ; [bp+4] caller AX
        push    bx                      ; [bp+2] caller BX
        push    bp                      ; [bp+0] caller BP
        mov     bp, sp
        mov     ax, ss                  ; AX = caller SS
        xor     bx, bx
        mov     bl, [cs:g_nest]
        cmp     bl, 4
        jae     .d16_busy
        inc     byte [cs:g_nest]
        shl     bx, 1
        mov     bx, [cs:slot_sp+bx]     ; disjoint 384-byte stack slot top
        push    cs
        pop     ss
        mov     sp, bx
        push    ax                      ; [frame+18] caller SS
        push    bp                      ; [frame+16] caller SP
        push    es                      ; [frame+14] xms_regs_t.es
        push    ds                      ; [frame+12] xms_regs_t.ds
        mov     ds, ax                  ; DS:BP -> caller [BP][BX][AX][FLAGS]
        push    di                      ; [frame+10] xms_regs_t.di
        push    si                      ; [frame+8]  xms_regs_t.si
        push    dx                      ; [frame+6]  xms_regs_t.dx
        push    cx                      ; [frame+4]  xms_regs_t.cx
        push    word [ds:bp+2]          ; [frame+2]  xms_regs_t.bx (explicit DS:!)
        push    word [ds:bp+4]          ; [frame+0]  xms_regs_t.ax
        mov     dx, [ds:bp+6]           ; caller FLAGS
        mov     ax, [ds:bp+4]           ; caller AX (check AH == 0Bh XMS_FN_MOVE)
        mov     bp, [ds:bp+0]           ; restore caller BP
        mov     bx, cs
        mov     ds, bx
        mov     es, bx
        ; Keep IF=0 for all short metadata functions (00h-0Ah, 0Ch-12h) so every
        ; allocator/handle/UMB/HMA/A20 mutation is strictly atomic against IRQ
        ; reentrancy (H1). Re-enable IF (if caller had IF=1) only for XMS Move (0Bh).
        cmp     ah, 0Bh
        jne     .d16_nosti
        test    dh, 02h                 ; re-enable IF only if caller had IF=1
        jz      .d16_nosti
        sti
.d16_nosti:
        mov     ax, sp                  ; &xms_regs_t on drv_stack (SS=DS=CS)
        call    xms_dispatch_

        cli
        dec     byte [g_nest]           ; DS == CS (avoids CS: write after 286 LOADALL)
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
        popf                            ; restore caller FLAGS (incl. IF & DF)
        retf
.d16_busy:
        pop     bp
        pop     bx
        pop     ax
        xor     ax, ax
        mov     bl, 80h
        popf
        retf

%if XMM_TIER >= 2
;----------------------------------------------------------------------------
; 32-bit super-function path (#70, 386+ only): reentrant stack-based marshal
; of EAX/EBX/ECX/EDX into xms_regs32_t on a disjoint drv_stack slot.
; Caller DI (EDI[15:0]) is preserved on the caller stack across the epilogue!
;----------------------------------------------------------------------------
.d32:
        pushf                           ; [bp+12] caller FLAGS
        cli
        cld                             ; Watcom C ABI requires DF=0
        push    eax                     ; [bp+8]  caller EAX
        push    ebx                     ; [bp+4]  caller EBX
        push    di                      ; [bp+2]  caller DI (preserved!)
        push    bp                      ; [bp+0]  caller BP
        mov     bp, sp
        mov     ax, ss
        xor     bx, bx
        mov     bl, [cs:g_nest]
        cmp     bl, 4
        jae     .d32_busy
        inc     byte [cs:g_nest]
        shl     bx, 1
        mov     bx, [cs:slot_sp+bx]
        push    cs
        pop     ss
        mov     sp, bx
        push    ax                      ; [frame+22] caller SS
        push    bp                      ; [frame+20] caller SP
        push    es                      ; [frame+18] caller ES
        push    ds                      ; [frame+16] caller DS
        mov     ds, ax                  ; DS:BP -> caller [BP][DI][EBX][EAX][FLAGS]
        push    edx                     ; [frame+12] xms_regs32_t.edx
        push    ecx                     ; [frame+8]  xms_regs32_t.ecx
        push    dword [ds:bp+4]         ; [frame+4]  xms_regs32_t.ebx (explicit DS:!)
        push    dword [ds:bp+8]         ; [frame+0]  xms_regs32_t.eax
        mov     bp, [ds:bp+0]           ; restore caller BP
        mov     ax, cs
        mov     ds, ax
        mov     es, ax
        ; All 32-bit super-fns (88h/89h/8Eh/8Fh) are short metadata operations:
        ; run with IF=0 for strict IRQ atomicity (H1); caller IF restored on popf.
        mov     ax, sp                  ; &xms_regs32_t on drv_stack
        call    xms_dispatch32_

        cli
        dec     byte [g_nest]           ; DS == CS
        mov     bp, sp
        mov     es, [bp+22]             ; caller SS
        mov     di, [bp+20]             ; caller SP -> [orig_BP][orig_DI][EBX][EAX][FLAGS]
        mov     eax, [bp+0]             ; result EAX
        mov     [es:di+8], eax
        mov     eax, [bp+4]             ; result EBX
        mov     [es:di+4], eax
        mov     ecx, [bp+8]             ; result ECX
        mov     edx, [bp+12]            ; result EDX
        mov     ds, [bp+16]             ; caller DS
        mov     bx, [bp+18]             ; caller ES
        push    es
        pop     ss
        mov     sp, di
        mov     es, bx
        pop     bp
        pop     di                      ; restore caller DI!
        pop     ebx
        pop     eax
        popf
        retf
.d32_busy:
        pop     bp
        pop     di
        pop     ebx
        pop     eax
        xor     eax, eax
        mov     bl, 80h
        popf
        retf
%endif

%ifdef XMM_CACHE
;----------------------------------------------------------------------------
; cache_peek_thunk / cache_poke_thunk / cache_copy_thunk: reentrant far entries
; the caching blob calls back through cfg->peek/poke/copy. Each entry claims the
; next disjoint drv_stack slot via g_nest and saves the blob's SS:SP:DS:ES on
; that slot (no static globals, no hardcoded +768 collision with nested IRQs),
; clears DF for Watcom C, and preserves caller FLAGS (IF/DF).
;----------------------------------------------------------------------------
cache_peek_thunk_:                      ; far unsigned int(unsigned long phys) (DX:AX -> AX)
        pushf
        cli
        cld
        push    bx                      ; preserve all Watcom callee-saved regs (HR1)
        push    cx
        push    dx
        push    di
        push    bp
        push    si
        mov     bp, sp                  ; caller SS:BP -> [SI][BP][DI][DX][CX][BX][FLAGS]
        mov     si, ss                  ; SI = caller SS
        xor     cx, cx
        mov     cl, [cs:g_nest]
        cmp     cl, 4
        jae     .pk_busy
        inc     byte [cs:g_nest]
        mov     bx, cx
        shl     bx, 1
        mov     cx, [cs:slot_sp+bx]     ; CX = disjoint slot top
        mov     bx, [bp+10]             ; reload caller BX (unused by peek, clean)
        push    cs
        pop     ss
        mov     sp, cx
        push    si                      ; caller SS
        push    bp                      ; caller SP
        push    ds
        push    es
        mov     ds, si
        mov     cl, [ds:bp+13]          ; caller FLAGS high byte (explicit DS:!)
        push    cs
        pop     ds
        push    cs
        pop     es
        test    cl, 02h
        jz      .pk_nosti
        sti
.pk_nosti:
        call    cache_peek_c_           ; phys in DX:AX -> AX
        cli
        dec     byte [g_nest]
        pop     es
        pop     ds
        pop     bp
        pop     si
        mov     ss, si
        mov     sp, bp
        pop     si
        pop     bp
        pop     di
        pop     dx
        pop     cx
        pop     bx
        popf
        retf
.pk_busy:
        pop     si
        pop     bp
        pop     di
        pop     dx
        pop     cx
        pop     bx
        xor     ax, ax
        popf
        retf

cache_poke_thunk_:                      ; far void(unsigned long phys, unsigned int val) (DX:AX, BX)
        pushf
        cli
        cld
        push    bx                      ; preserve all Watcom callee-saved regs (HR1)
        push    cx
        push    dx
        push    di
        push    bp
        push    si
        mov     bp, sp                  ; caller SS:BP -> [SI][BP][DI][DX][CX][BX][FLAGS]
        mov     si, ss
        xor     cx, cx
        mov     cl, [cs:g_nest]
        cmp     cl, 4
        jae     .po_busy
        inc     byte [cs:g_nest]
        push    bx
        mov     bx, cx
        shl     bx, 1
        mov     cx, [cs:slot_sp+bx]
        pop     bx                      ; restore val in BX for cache_poke_c_
        push    cs
        pop     ss
        mov     sp, cx
        push    si
        push    bp
        push    ds
        push    es
        mov     ds, si
        mov     cl, [ds:bp+13]          ; caller FLAGS high byte (explicit DS:!)
        push    cs
        pop     ds
        push    cs
        pop     es
        test    cl, 02h
        jz      .po_nosti
        sti
.po_nosti:
        call    cache_poke_c_           ; phys in DX:AX, val in BX
        cli
        dec     byte [g_nest]
        pop     es
        pop     ds
        pop     bp
        pop     si
        mov     ss, si
        mov     sp, bp
.po_busy:
        pop     si
        pop     bp
        pop     di
        pop     dx
        pop     cx
        pop     bx
        popf
        retf

cache_copy_thunk_:                      ; far void(void) (IF-preserving, preserves all regs HR1!)
        pushf
        cli
        cld
        push    ax
        push    bx
        push    cx
        push    dx
        push    di
        push    bp
        push    si
        mov     bp, sp                  ; caller SS:BP -> [SI][BP][DI][DX][CX][BX][AX][FLAGS]
        mov     si, ss
        xor     cx, cx
        mov     cl, [cs:g_nest]
        cmp     cl, 4
        jae     .cp_busy
        inc     byte [cs:g_nest]
        mov     bx, cx
        shl     bx, 1
        mov     cx, [cs:slot_sp+bx]
        push    cs
        pop     ss
        mov     sp, cx
        push    si
        push    bp
        push    ds
        push    es
        mov     ds, si
        mov     cl, [ds:bp+15]          ; caller FLAGS high byte (explicit DS:!)
        push    cs
        pop     ds
        push    cs
        pop     es
        test    cl, 02h
        jz      .cp_nosti
        sti
.cp_nosti:
        call    cache_copy_c_           ; void: copies cfg->bench_* via g_xfer
        cli
        dec     byte [g_nest]
        pop     es
        pop     ds
        pop     bp
        pop     si
        mov     ss, si
        mov     sp, bp
.cp_busy:
        pop     si
        pop     bp
        pop     di
        pop     dx
        pop     cx
        pop     bx
        pop     ax
        popf
        retf
%endif

;----------------------------------------------------------------------------
; Initialised DATA (copied with the blob; survives the BSS-zero)
;----------------------------------------------------------------------------
        segment _DATA
g_inited        db 0                    ; 0=uninit, 1=ready, 2=init in progress
%if XMM_TIER >= 2
g_is386         db 0                    ; 1 iff CPU is 386+ (gates the 32-bit super-fns, #70)
%endif
        align   2
slot_sp         dw drv_stack + 2048, drv_stack + 1536, drv_stack + 1024, drv_stack + 512

;----------------------------------------------------------------------------
; Engine BSS (0xC000-based; zeroed by the one-time init)
;----------------------------------------------------------------------------
        segment _BSS
        alignb 2
g_nest:         resb 1                  ; active XMS dispatch nesting depth (0..4)
                resb 1
save_ss:        resw 1                  ; one-time INIT stack save only
save_sp:        resw 1
drv_stack:      resb 2048               ; 4 disjoint 512-byte reentrant slots (CR2)
drv_stack_top:
%ifdef XMM_CACHE
_cseam_peek_fp: resd 1                  ; runtime far ptr to cache_peek_thunk (built in hook)
_cseam_poke_fp: resd 1                  ; runtime far ptr to cache_poke_thunk
_cseam_copy_fp: resd 1                  ; runtime far ptr to cache_copy_thunk
%endif
