;============================================================================
; ems_head.asm - entry head for the SEPARATE tier-0 EMS blob (#78 step 2/3)
;
; EMS is built as its own base-0 raw-bin blob (ems_* + board/jit/board_detect +
; ck_io + ems67), distinct from the XMS engine blob. The low stub places it
; ONLY when INIT recognizes a board; with no board the whole blob (code+data+BSS,
; its own DGROUP) is never made resident -- the ~9.5 KB is reclaimed. A separate
; blob is required because Watcom keeps near data/BSS in DGROUP, so EMS data/BSS
; cannot be tail-ordered out of the XMS engine's DGROUP; only an independent
; DGROUP reclaims cleanly.
;
; Fixed entry offsets at the blob base (the stub targets these by offset, an ABI
; mirroring xmmeng.asm's eng_base):
;   offset 0  EMS_OFF_INT67  - INT 67h trampoline target (lazy-init, then dispatch)
;   offset 3  EMS_OFF_DETECT - INIT probe: bd_detect(0); AX != 0 iff a board answers
;
; Init is LAZY (first INT 67h call), like the XMS engine: a CONFIG.SYS-time C
; call hangs the kernel (#64/#66). The stub's INIT probe (offset 3) calls only
; bd_detect (pure I/O + const tables, no manager state) to make the keep/reclaim
; decision; ems_autostart (re-detect + seed) runs on the first INT 67h call.
;============================================================================
        bits 16
        cpu  8086                       ; EMS is tier-0 only -> 8086-safe codegen

        segment _TEXT  public class=CODE  use16
        segment _ITEXT public class=ITEXT use16
        segment _DATA  public class=DATA  use16
        segment _BSS   public class=BSS   use16
        group DGROUP _TEXT _ITEXT _DATA _BSS

        segment _TEXT

        extern int67_handler            ; ems67.asm  - INT 67h dispatcher
        extern ems_detect_level_        ; ems_provider.c - int ems_detect_level(int arg: AL=tier, AH=level cap)
        extern ems_autostart_           ; ems_provider.c - int ems_autostart(int tier)
        extern ems_uma_pin_             ; ems_provider.c - unsigned ems_uma_pin(int arg) (/EMSHIGH)
        extern _edata                   ; start of EMS blob BSS
        extern _end                     ; end   of EMS blob BSS

;----------------------------------------------------------------------------
; Entry table at the blob base (offset 0). `strict near` forces the 3-byte E9
; form (NASM optimizes a plain `jmp near` forward ref to a 2-byte EB), keeping
; the offsets deterministic so the stub's EMS_OFF_* constants stay valid.
;----------------------------------------------------------------------------
ems_blob_base:
        jmp     strict near ems_int67_entry   ; offset 0  (EMS_OFF_INT67)
        jmp     strict near ems_detect_thunk  ; offset 3  (EMS_OFF_DETECT)
        jmp     strict near ems_umapin_thunk  ; offset 6  (EMS_OFF_UMAPIN, /EMSHIGH)

;----------------------------------------------------------------------------
; ems_int67_entry: the hooked INT 67h vector (via the stub trampoline) lands
; here. On the FIRST call, zero this blob's BSS and seed the provider
; (ems_autostart re-detects + binds the board), preserving the live client regs
; across it; then fall through to int67_handler with the client regs intact.
;----------------------------------------------------------------------------
ems_int67_entry:
        cmp     byte [cs:g_ems_inited], 1
        je      int67_handler           ; already up -> straight to the dispatcher

        ; --- first call: atomic 0 -> 2 -> 1 under CLI ---
        cli
        cld
        cmp     byte [cs:g_ems_inited], 1
        je      int67_handler
        cmp     byte [cs:g_ems_inited], 0
        je      .init_go
        ; g_ems_inited == 2: IRQ/TSR re-entered INT 67h during one-time init
        mov     ah, 80h                 ; EMS_ERR_INTERNAL / busy
        iret
.init_go:
        mov     byte [cs:g_ems_inited], 2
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
        ; zero the EMS BSS [_edata,_end) (ES=CS=blob seg; BSS not present in the blob)
        mov     ax, cs
        mov     es, ax
        mov     di, _edata
        mov     cx, _end
        sub     cx, di
        xor     al, al
        cld
        rep     stosb
        ; seed on the blob's private stack (small-model C needs SS=DS=blob seg)
        mov     [cs:ems_isave_ss], ss
        mov     [cs:ems_isave_sp], sp
        mov     bp, sp
        mov     dx, [bp+24]             ; caller FLAGS from INT 67h frame
        mov     ax, cs
        mov     ss, ax
        mov     sp, ems_init_stack_top
        mov     ds, ax
        mov     es, ax
        test    dh, 02h
        jz      .init_nosti
        sti
.init_nosti:
        xor     ax, ax                  ; ems_autostart(0 /*tier 0*/)
        call    ems_autostart_
        cli
        mov     byte [g_ems_inited], 1
        mov     ss, [ems_isave_ss]
        mov     sp, [ems_isave_sp]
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
        jmp     int67_handler           ; now dispatch this call (regs intact)

;----------------------------------------------------------------------------
; ems_detect_thunk: the stub far-calls this at INIT to decide keep vs reclaim
; AND which API level to keep.
;----------------------------------------------------------------------------
ems_detect_thunk:
        pushf
        cli
        cld
        mov     [cs:ems_arg], ax        ; caller AX: AL = tier, AH = level cap
        mov     [cs:ems_isave_ss], ss   ; (AH=32h is the /EMS32 lean force)
        mov     [cs:ems_isave_sp], sp
        mov     ax, cs
        mov     ss, ax
        mov     sp, ems_init_stack_top
        mov     ds, ax
        mov     es, ax
        mov     ax, [ems_arg]
        call    ems_detect_level_       ; ems_detect_level(AL=tier | AH<<8=cap)
        cli
        mov     ss, [ems_isave_ss]
        mov     sp, [ems_isave_sp]
        popf
        retf                            ; AX = 0 none / 0x40 full / 0x32 lean

;----------------------------------------------------------------------------
; ems_umapin_thunk (/EMSHIGH): the stub far-calls this at INIT -- BEFORE
; uma_find -- to park the driver's residency page in frame window 3.
;----------------------------------------------------------------------------
ems_umapin_thunk:
        pushf
        cli
        cld
        mov     [cs:ems_arg], ax
        mov     [cs:ems_isave_ss], ss
        mov     [cs:ems_isave_sp], sp
        mov     ax, cs
        mov     ss, ax
        mov     sp, ems_init_stack_top
        mov     ds, ax
        mov     es, ax
        mov     ax, [ems_arg]
        call    ems_uma_pin_            ; unsigned ems_uma_pin(int arg)
        cli
        mov     ss, [ems_isave_ss]
        mov     sp, [ems_isave_sp]
        popf
        retf                            ; AX = claim seg / 0

;----------------------------------------------------------------------------
; Initialised DATA (copied with the blob; survives the BSS-zero)
;----------------------------------------------------------------------------
        segment _DATA
g_ems_inited    db 0                    ; 0=uninit, 1=ready, 2=init in progress
ems_arg         dw 0                    ; caller AX stashed across the stack switch
                                        ; (detect/umapin thunks; _DATA: survives copy)

;----------------------------------------------------------------------------
; Blob BSS (zeroed by the one-time init). A private init stack for the lazy
; seed / detect calls (the dispatcher has its own stack in ems67.asm).
;----------------------------------------------------------------------------
        segment _BSS
        alignb 2
ems_isave_ss:       resw 1
ems_isave_sp:       resw 1
ems_init_stack:     resb 512
ems_init_stack_top:
