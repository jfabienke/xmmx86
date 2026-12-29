;============================================================================
; xmmx86.asm - XMMx86 low stub: init-time tier-tailored load-high (#67, #77)
;
; The driver carries THREE base-0 engine blobs -- one per CPU tier (8086/286/
; 386, built by build_loadhigh.sh) -- plus a per-tier reloc table, all incbin'd
; here. At DEVICE= INIT the stub detects the CPU, selects the matching blob, and
; places ONLY that blob one of two ways (the other two blobs + all init code are
; reclaimed by DOS):
;
;   LOAD-HIGH (build -dLOADHIGH): verify free UMA RAM (write/read/restore), copy
;     the selected blob DIRECTLY into a claimed UMB (no relocation -- base 0),
;     point eng_entry at it, hand it the UMB remainder (#74), hook INT 2Fh, and
;     report a resident-end right after this tiny stub. The engine takes only its
;     tier's worth of UMB (an 8086 ~4 KB, not ~12 KB), freeing UMB for the user.
;
;   LOW (default): relocate the selected blob for the compact resident address
;     (init_base) IN PLACE, then copy it down there and keep it resident. An 8086
;     keeps ~4 KB resident instead of the full ~12 KB. Boots everywhere.
;
; Copy-down safety: the dest (init_base, low) is below the source blob (high), so
; a FORWARD rep movsb never overwrites a source byte before reading it. The copy
; clobbers this init code (_ITEXT), so it runs from the resident _TEXT
; (finalize_low) and the reloc + INT 2Fh hook happen BEFORE the copy.
;
; Build: nasm -dENG_END0=.. -dENG_END1=.. -dENG_END2=.. [-dLOADHIGH] xmmx86.asm
;        (incbin eng_t{0,1,2}.bin + reloc_t{0,1,2}.bin);
;        wlink ORDER CLNAME CODE CLNAME ITEXT format raw bin.
;============================================================================
        bits 16
        cpu 8086                        ; the stub runs BEFORE CPU detection -> 8086-safe

; Per-tier engine extents (code+data+BSS) from each tier's xmmeng map (#77).
; build_loadhigh.sh passes -dENG_END0/1/2; the defaults keep standalone assembly
; working (and are refreshed by the build).
%ifndef ENG_END0
%define ENG_END0 0x103A                 ; tier 0 (8086)
%endif
%ifndef ENG_END1
%define ENG_END1 0x2C5C                 ; tier 1 (286)
%endif
%ifndef ENG_END2
%define ENG_END2 0x2CDA                 ; tier 2 (386)
%endif

%ifndef UMA_LO
%define UMA_LO 0D000h                     ; scan floor (skip A000-CFFF: video / VGA option ROM)
%endif
%ifndef UMA_HI
; Scan ceiling D000-DFFF. NOT E000-FFFF: E000-EFFF is commonly the system-BIOS
; shadow -- writable RAM but IN USE (#67). A /CLAIM= override can widen it on
; hardware where E000-EFFF is genuinely free UMA.
%define UMA_HI 0E000h
%endif

        segment _TEXT  public align=1 class=CODE  use16
        segment _ITEXT public align=1 class=ITEXT use16
        group DGROUP _TEXT _ITEXT

        segment _TEXT

;----------------------------------------------------------------------------
; Device header + resident data (the only conventional residue after INIT)
;
; The 8-char name at offset 0Ah is what the canonical EMS probe reads (INT 67h
; vector -> name at [seg:000Ah]). With EMS built we name the driver "EMMXXXX0"
; and hook INT 67h to this segment's ems_entry_tramp, so that probe succeeds.
; XMS is unaffected: XMS clients detect via INT 2Fh 4300h, never the device name
; -- so one EMS-named header serves both managers, no second header needed.
;----------------------------------------------------------------------------
header:
        dd      -1
        dw      08000h
        dw      strategy
        dw      interrupt
%ifdef EMS
        db      'EMMXXXX0'                ; EMS probe finds this at [seg:000Ah]
%else
        db      'XMSXXXX0'
%endif

rh_off    dw    0
rh_seg    dw    0
old_2f    dd    0
old_15    dd    0                        ; chained INT 15h vector (tier >= 1)
eng_entry dd    0                        ; far ptr to the engine (UMB:0, or low fallback)
cur_tier  db    0                        ; CPU tier (0=8086, 1=286, 2=386+)
int15_hooked db 0                        ; 1 once first non-Version XMS call hooked INT 15h (CR5)
boot_recl_kb dw 0                        ; REMP384/OPTi reclaimed KB at INIT (deducted at first use)
; Resident copy of sel_engend: _ITEXT sel_* are clobbered by copy-down, and
; finalize_low clobbers AX writing boot_ext_* and calling *_present.
r_engend     dw 0
%ifdef EMS
%define NEED_R_EXCL 1
%endif
%ifdef CACHE
%define NEED_R_EXCL 1
%endif
%ifdef NEED_R_EXCL
r_excl_cnt   db 0
             db 0
r_excl_tbl   times 8 dw 0               ; resident copy of excl_tbl (survives copy-down!)
%endif
%ifdef EMS
ems_kept  db    0                        ; 1 if the EMS blob was placed (a board was found)
ems_eng   dd    0                        ; far ptr to the placed EMS blob INT 67h entry
ems_seg      dw 0                        ; placed EMS blob segment           (INIT scratch)
ems_base_off dw 0                        ; placed EMS blob base offset        (INIT scratch)
ems_det_ptr  dd 0                        ; far ptr to the EMS blob detect entry (INIT scratch)
r_ems_end    dw 0                        ; chosen EMS blob resident extent (bytes): set by
                                         ; ems_present from the detected level (LTEMM-style):
                                         ; ENG_END_EMS_40 (full 4.0) or ENG_END_EMS_32 (lean 3.2)
ems32_flag   db 0                        ; /EMS32: force lean 3.2 residency + level
emshigh_flag db 0                        ; /EMSHIGH: one-page pin, driver goes high
emshigh_pinned db 0                      ; 1 iff /EMSHIGH pinned window 3 (for low fallback unpin)
ems_cur_base dw 0                        ; current base of the in-image EMS blob reloc
                                         ; words (the /EMSHIGH pre-pass runs it in place)
EMS_OFF_INT67  equ 0                     ; EMS blob entry offsets (ems_head.asm ABI)
EMS_OFF_DETECT equ 3
EMS_OFF_UMAPIN equ 6                     ; /EMSHIGH: detect + pin window 3 as UMA
; Three EMS-blob extents (build_loadhigh passes the real ones; segments are
; ordered ...BSS CODE40 CODEINIT):
;   _32   = DGROUP end (lean 3.2; the 4.0 CODE40 tail AND CODEINIT reclaimed)
;   _40   = end of CODE40 (full 4.0; the CODEINIT detect tail reclaimed)
;   _FULL = whole blob incl CODEINIT -- copied/relocated whole (the detect-thunk
;           runs from CODEINIT at INIT) and the size the UMB run must reserve.
; r_ems_end (resident-end) is set to _40 or _32; _FULL is only for copy + reserve.
%ifndef ENG_END_EMS_32
%define ENG_END_EMS_32 0x2190
%endif
%ifndef ENG_END_EMS_40
%define ENG_END_EMS_40 0x2800
%endif
%ifndef ENG_END_EMS_FULL
%define ENG_END_EMS_FULL 0x2980
%endif
EMS_PARA equ (ENG_END_EMS_FULL + 15) / 16  ; UMB-high pre-reservation: whole blob (incl CODEINIT)
%endif
%ifdef CACHE
cache_kept     db 0                      ; 1 if the caching blob was placed (a board was found)
cache_seg      dw 0                      ; placed caching blob segment         (INIT scratch)
cache_base_off dw 0                      ; placed caching blob base offset     (INIT scratch)
cache_det_ptr  dd 0                      ; far ptr to the caching blob detect entry (INIT scratch)
cache_cur_base dw 0                      ; current base of the in-image blob reloc words: the #73
                                         ; UMA-pin pre-pass relocates the image for blob_cache and
                                         ; runs it in place, so relocation must be delta-composable
pin_pool_v     dw 0                      ; #73: pool page count when board UMA was pinned (0 = none)
pin_frame_v    dw 0                      ; 64 KB base frame seg of pinned board (for CHIP exclude)
board_flag     db 0                      ; board axis: 1 = INIT detect found a board -> x-variant
                                         ; engine selected, blob placed, CACHE_PARA reserved
CACHE_OFF_SEED   equ 0                   ; caching blob entry offsets (cache_head.asm ABI)
CACHE_OFF_DETECT equ 3
CACHE_OFF_UMAPIN equ 11                  ; INIT: detect + pin board top pages as UMA (#73)
; The caching blob has no reclaimable tail (CODE/ITEXT/DATA/BSS only), so when a
; board is found the WHOLE blob stays resident: ENG_END_CACHE_FULL is the copy
; size, the UMB pre-reservation, AND the resident extent.
%ifndef ENG_END_CACHE_FULL
%define ENG_END_CACHE_FULL 0x9cc
%endif
CACHE_PARA equ (ENG_END_CACHE_FULL + 15) / 16
%endif

%ifdef CHIP
chip_base_off  dw 0                      ; in-image blob base for the reloc (= blob_chip)
chip_cur_base  dw 0                      ; current base of the reloc words (0 = build-time base)
chip_prov_ptr  dd 0                      ; far ptr to blob_chip + CHIP_OFF_PROVISION (INIT scratch)
CHIP_OFF_PROVISION equ 0                 ; chip blob entry offset (chip_head.asm ABI)
%endif

strategy:
        mov     [cs:rh_off], bx
        mov     [cs:rh_seg], es
        retf

interrupt:
        ; 8086-safe (a real 8088 has no #UD trap): save/restore GP regs + FLAGS. #69
        pushf
        cld
        push    ax
        push    cx
        push    dx
        push    bx
        push    bp
        push    si
        push    di
        push    ds
        push    es
        mov     ax, cs
        mov     ds, ax
        les     bx, [rh_off]
        cmp     byte [es:bx+2], 0
        jne     .done
        call    do_init
.done:
        les     bx, [rh_off]
        mov     word [es:bx+3], 0100h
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
        retf

;----------------------------------------------------------------------------
; INT 2Fh handler (resident). 4300h -> AL=80h; 4310h -> ES:BX = entry tramp.
;----------------------------------------------------------------------------
int2f_handler:
        cmp     ax, 4300h
        je      .installed
        cmp     ax, 4310h
        je      .getentry
        cmp     word [cs:old_2f+2], 0
        jnz     .chain2f
        cmp     word [cs:old_2f], 0
        jz      .ret2f
.chain2f:
        jmp     far [cs:old_2f]
.installed:
        mov     al, 80h
.ret2f:
        iret
.getentry:
        push    cs
        pop     es
        mov     bx, xms_entry_tramp
        iret

;----------------------------------------------------------------------------
; hook_2f (resident _TEXT): chain + install our INT 2Fh handler ONLY AFTER
; eng_entry and the engine image are completely populated (HR12). Does NOT
; hook INT 15h -- XMS 3.0 defers INT 15h hooking to the first non-Version call!
;----------------------------------------------------------------------------
hook_2f:
        push    ax
        push    bx
        push    dx
        push    ds
        push    es
        mov     ax, 352Fh
        int     21h
        mov     [cs:old_2f], bx
        mov     [cs:old_2f+2], es
        mov     ax, cs
        mov     ds, ax
        mov     dx, int2f_handler
        mov     ax, 252Fh
        int     21h
        pop     es
        pop     ds
        pop     dx
        pop     bx
        pop     ax
        ret

;----------------------------------------------------------------------------
; INT 15h handler (resident, hooked lazily on first non-Version XMS call, CR5):
;   - AH=88h: report 0 KB (AX=0, CF=0) since XMS now owns extended memory.
;   - AH=87h: preserve physical A20 state across BIOS extended block move.
;   - All other functions: chain directly to old_15.
;----------------------------------------------------------------------------
int15_handler:
        cmp     ah, 88h
        je      .h88
        cmp     ah, 87h
        je      .h87
.chain_chk:
        cmp     word [cs:old_15+2], 0
        jnz     .chain15
        cmp     word [cs:old_15], 0
        jz      .ret15
.chain15:
        jmp     far [cs:old_15]
.h88:
        xor     ax, ax
        push    bp
        mov     bp, sp
        and     byte [bp+6], 0FEh       ; clear caller CF on IRET frame
        pop     bp
.ret15:
        iret
.h87:
        cmp     word [cs:old_15+2], 0
        jnz     .h87_go
        cmp     word [cs:old_15], 0
        jz      .ret15
.h87_go:
        push    ax                      ; [bp+8] orig AX
        call    stub_a20_test           ; AL = physical A20 before BIOS call (0/1)
        push    ax                      ; [bp+6] a20_pre
        push    bp
        mov     bp, sp
        mov     ax, [bp+4]              ; restore caller AX before chaining
        pop     bp
        pushf
        call    far [cs:old_15]
        pushf                           ; [bp+4] BIOS return FLAGS
        push    ax                      ; [bp+2] BIOS return AX
        push    bp                      ; [bp+0] caller BP
        mov     bp, sp
        call    stub_a20_test           ; AL = physical A20 after BIOS call
        cmp     al, [bp+6]
        je      .h87_done
        mov     al, [bp+6]
        call    stub_a20_set            ; restore physical A20 to pre-call state (CF=1 on fail)
        jnc     .h87_done
        ; HR3: A20 restore failed -> report BIOS INT 15h/87h error 03h (A20 gate fail, CF=1, ZF=0)
        mov     byte [bp+3], 03h        ; AH in saved BIOS return AX
        and     word [bp+4], 0FFBFh     ; clear ZF
        or      word [bp+4], 0001h      ; set CF
.h87_done:
        mov     ax, [bp+4]
        and     ax, 0041h               ; propagate BIOS CF & ZF
        and     word [bp+14], 0FFBEh
        or      [bp+14], ax
        pop     bp
        pop     ax
        add     sp, 6                   ; drop [BIOS_FLAGS][a20_pre][orig_AX]
        iret

; Physical A20 check (0000:0000 vs FFFF:0010, 32 words + CLI tie-breaker if
; all 32 words happen to match identically, HR3). Returns AL=1 on, 0 off.
stub_a20_test:
        push    cx
        push    si
        push    di
        push    ds
        push    es
        xor     ax, ax
        mov     ds, ax
        dec     ax
        mov     es, ax
        xor     si, si
        mov     di, 0010h
        mov     cx, 32
        cld
        repe    cmpsw
        jne     .sat_on
        ; All 32 words equal: brief CLI tie-breaker on 0000:0000 (never writes FFFF:0010).
        ; Capture result in AL BEFORE popf so popf never overwrites ZF from cmp (HR3)!
        pushf
        cli
        mov     ax, [ds:0]
        not     word [ds:0]
        mov     cx, [ds:0]
        cmp     [es:0010h], cx
        mov     [ds:0], ax
        mov     al, 0                   ; assume mirrored (wrapped -> A20 off)
        je      .sat_popf
        mov     al, 1                   ; different -> A20 on!
.sat_popf:
        popf
        jmp     short .sat_ret
.sat_on:
        mov     al, 1
.sat_ret:
        pop     es
        pop     ds
        pop     di
        pop     si
        pop     cx
        ret

; Restore physical A20 to AL (0 or 1) using 8042 KBC (with timeout, no scancode
; drain) and Port 0x92 fallback. Preserves all GP regs except AX.
stub_a20_set:
        pushf
        cli
        push    cx
        push    dx
        mov     dl, al                  ; DL = desired A20 (0 or 1)
        ; Try 8042 KBC if no pending keystroke in OBF
        in      al, 64h
        test    al, 01h
        jnz     .sas_p92
        call    .kbc_ibf
        jnc     .sas_p92
        mov     al, 0D0h
        out     64h, al
        call    .kbc_obf
        jnc     .sas_p92
        in      al, 60h
        or      al, 01h                 ; keep !RESET high
        and     al, 0FDh
        test    dl, dl
        jz      .sas_kbc_wr
        or      al, 02h
.sas_kbc_wr:
        mov     dh, al
        call    .kbc_ibf
        jnc     .sas_p92
        mov     al, 0D1h
        out     64h, al
        call    .kbc_ibf
        jnc     .sas_p92
        mov     al, dh
        out     60h, al
        call    .kbc_ibf
        call    stub_a20_test
        cmp     al, dl
        je      .sas_done
.sas_p92:
        in      al, 92h
        and     al, 0FCh                ; clear reset bit 0 and A20 bit 1
        test    dl, dl
        jz      .sas_p92_wr
        or      al, 02h
.sas_p92_wr:
        out     92h, al
        ; Bounded settle/verify loop for Port 92h A20 transition (HR3).
        ; Returns CF=0 on verified match, CF=1 if all 64 attempts failed!
        mov     cx, 64
.sas_p92_vfy:
        call    stub_a20_test
        cmp     al, dl
        je      .sas_done
        loop    .sas_p92_vfy
        pop     dx
        pop     cx
        popf
        stc                             ; CF=1: physical A20 failed to match target
        ret
.sas_done:
        pop     dx
        pop     cx
        popf
        clc                             ; CF=0: verified
        ret
.kbc_ibf:
        xor     cx, cx
.kbc_ibf_lp:
        in      al, 64h
        test    al, 02h
        jz      .kbc_ok
        loop    .kbc_ibf_lp
        clc
        ret
.kbc_obf:
        xor     cx, cx
.kbc_obf_lp:
        in      al, 64h
        test    al, 01h
        jnz     .kbc_ok
        loop    .kbc_obf_lp
        clc
        ret
.kbc_ok:
        stc
        ret

;----------------------------------------------------------------------------
; xms_entry trampoline (resident): XMS 2.0/3.0 mandatory hookable 5-byte header
; (EB 03 90 90 90 = jmp short $+5; nop; nop; nop) before the far jmp.
;----------------------------------------------------------------------------
xms_entry_tramp:
        jmp     short .xms_go
        nop
        nop
        nop
.xms_go:
        ; XMS 3.0 (CR5): capture live INT 15h AH=88h and hook IVT 15h ONLY on the
        ; FIRST non-Version (AH != 00h) XMS call, never at DEVICE= INIT!
        ; 3-state lock: 0=uninit, 2=in-progress (reentry refused!), 1=complete.
        pushf
        cmp     byte [cs:int15_hooked], 1
        je      .xms_go_done
        test    ah, ah
        jnz     .x15_cold
.xms_go_done:
        popf
        jmp     far [cs:eng_entry]
.x15_cold:
        cli
        cmp     byte [cs:int15_hooked], 1
        je      .xms_go_done
        cmp     byte [cs:int15_hooked], 0
        je      .x15_start
        ; int15_hooked == 2: nested IRQ/TSR re-entered XMS during INT 15h capture!
        popf
        xor     ax, ax
        mov     bl, 80h                 ; XMS_ERR_NOT_IMPL / busy during init
        retf
.x15_start:
        mov     byte [cs:int15_hooked], 2
        cmp     byte [cs:cur_tier], 1
        jae     .x15_cap
        mov     byte [cs:int15_hooked], 1
        jmp     .xms_go_done
.x15_cap:
        ; Save ALL caller registers around incumbent INT 15h/88h (CR5).
        ; On 386+ (cur_tier >= 2), preserve full 32-bit EAX/EBX/ECX/EDX/ESI/EDI/EBP
        ; so XMS 3.0 super-fns (AH=89h EDX, AH=8Fh EBX) never lose high 16 bits!
        cmp     byte [cs:cur_tier], 2
        jae     .x15_p32
        push    ax
        push    bx
        push    cx
        push    dx
        push    si
        push    di
        push    bp
        jmp     short .x15_pseg
.x15_p32:
        db      66h                     ; push eax
        push    ax
        db      66h                     ; push ebx
        push    bx
        db      66h                     ; push ecx
        push    cx
        db      66h                     ; push edx
        push    dx
        db      66h                     ; push esi
        push    si
        db      66h                     ; push edi
        push    di
        db      66h                     ; push ebp
        push    bp
.x15_pseg:
        push    ds
        push    es
        ; Query LIVE INT 15h AH=88h (after any post-CONFIG.SYS legacy drivers!)
        mov     ah, 88h
        clc
        int     15h
        jnc     .x15_got
        ; CF=1: read CMOS extended memory KB (reg 0x17 lo, 0x18 hi) under CLI
        cli
        mov     al, 17h
        out     70h, al
        in      al, 71h
        mov     ah, al
        mov     al, 18h
        out     70h, al
        in      al, 71h
        xchg    al, ah
.x15_got:
        cli                             ; incumbent INT 15h may have re-enabled IF!
        ; Deduct any CHIP REMP384/OPTi reclaimed KB
        mov     dx, [cs:boot_recl_kb]
        cmp     ax, dx
        jae     .x15_sub
        xor     ax, ax
        jmp     short .x15_wr
.x15_sub:
        sub     ax, dx
.x15_wr:
        les     bx, [cs:eng_entry]
        mov     [es:bx+8], ax           ; engine boot_ext_kb
        mov     word [es:bx+10], 1      ; engine boot_ext_valid = 1
        ; Hook IVT 15h directly under CLI (DOS INT 21h is not reentrant here)
        xor     ax, ax
        mov     es, ax
        mov     ax, [es:15h*4]
        mov     [cs:old_15], ax
        mov     ax, [es:15h*4+2]
        mov     [cs:old_15+2], ax
        mov     word [es:15h*4], int15_handler
        mov     [es:15h*4+2], cs
        mov     byte [cs:int15_hooked], 1   ; publish complete ONLY after IVT+header ready
        pop     es
        pop     ds
        cmp     byte [cs:cur_tier], 2
        jae     .x15_r32
        pop     bp
        pop     di
        pop     si
        pop     dx
        pop     cx
        pop     bx
        pop     ax
        jmp     .xms_go_done
.x15_r32:
        db      66h                     ; pop ebp
        pop     bp
        db      66h                     ; pop edi
        pop     di
        db      66h                     ; pop esi
        pop     si
        db      66h                     ; pop edx
        pop     dx
        db      66h                     ; pop ecx
        pop     cx
        db      66h                     ; pop ebx
        pop     bx
        db      66h                     ; pop eax
        pop     ax
        jmp     .xms_go_done

%ifdef EMS
;----------------------------------------------------------------------------
; ems_entry_tramp (resident): the hooked INT 67h vector points here; far-jmp to
; the engine's fixed EMS entry (engine:ENG_EMS_ENTRY -> int67_handler). The
; handler IRETs, so this is a plain jmp (the IRET frame is already on the stack).
;----------------------------------------------------------------------------
ems_entry_tramp:
        jmp     far [cs:ems_eng]

;----------------------------------------------------------------------------
; ems_present (resident _TEXT): on tier 0, place the SEPARATE EMS blob right
; after the placed engine, ask its INIT probe (offset EMS_OFF_DETECT) whether a
; board is present, and either KEEP it (hook INT 67h -> the blob) or RECLAIM it
; (rename the header so EMS isn't detected). The caller adjusts resident-end /
; the UMB claim from ems_kept. eng_entry must already point at the placed engine;
; CS = this stub segment. No device chaining: the header is named EMMXXXX0 and
; the blob exposes int67_handler at its base + EMS_OFF_INT67.
;----------------------------------------------------------------------------
ems_present:
        mov     byte [cs:ems_kept], 0
        cmp     byte [cs:cur_tier], 0
        jne     .done                   ; EMS is tier-0 only
        ; EMS blob base = engine base + engine extent (r_engend = resident sel_engend;
        ; sel_engend itself may already be clobbered by the engine copy-down)
        mov     ax, [cs:eng_entry]
        add     ax, [cs:r_engend]
        mov     [cs:ems_base_off], ax
        mov     ax, [cs:eng_entry+2]
        mov     [cs:ems_seg], ax
        call    ems_reloc_copy          ; relocate blob_ems for that base + place it there
        ; far-call the blob's detect entry: ems_detect_level(0) -> AX = 0 (no board)
        ; / 040h (full 4.0) / 032h (lean 3.2). The level also picks how much of the
        ; blob stays resident (LTEMM-style API-level reclaim).
        mov     ax, [cs:ems_base_off]
        add     ax, EMS_OFF_DETECT
        mov     [cs:ems_det_ptr], ax
        mov     ax, [cs:ems_seg]
        mov     [cs:ems_det_ptr+2], ax
        push    ds
        push    es
        push    cs
        pop     es                      ; ES:BX = resident r_excl_tbl, CX = count
        mov     bx, r_excl_tbl
        xor     cx, cx
        mov     cl, [cs:r_excl_cnt]
        xor     ax, ax                  ; AL = tier 0, AH = level cap (0 = auto)
        cmp     byte [cs:ems32_flag], 0
        je      .nocap
        mov     ah, 032h                ; /EMS32: cap the level -> lean residency
.nocap:
        ; M3: if /EMSHIGH pinned window 3 but uma_find failed (ems_seg == cs low load),
        ; set AH bit 7 so ems_detect_level unmaps window 3 and restores 4 windows!
        cmp     byte [cs:emshigh_pinned], 0
        je      .nounpin
        mov     dx, cs
        cmp     [cs:ems_seg], dx
        jne     .nounpin
        or      ah, 80h
.nounpin:
        call    far [cs:ems_det_ptr]
        pop     es
        pop     ds
        test    ax, ax
        jz      .noboard
        ; board found: choose the EMS resident extent from the level (default lean,
        ; bump to full only on 040h) BEFORE AX is reused for the hook below.
        mov     word [cs:r_ems_end], ENG_END_EMS_32
        cmp     ax, 040h
        jne     .ems_lvlset
        mov     word [cs:r_ems_end], ENG_END_EMS_40
.ems_lvlset:
        ; aim the INT 67h trampoline at the blob + hook the vector
        mov     ax, [cs:ems_base_off]
        add     ax, EMS_OFF_INT67
        mov     [cs:ems_eng], ax
        mov     ax, [cs:ems_seg]
        mov     [cs:ems_eng+2], ax
        push    es
        xor     cx, cx
        mov     es, cx                  ; IVT segment 0
        cli
        mov     word [es:67h*4], ems_entry_tramp
        mov     [es:67h*4+2], cs
        sti
        pop     es
        mov     byte [cs:ems_kept], 1
        ret
.noboard:
        ; no board: leave INT 67h unhooked and rename EMMXXXX0 -> XMSXXXX0 so the
        ; device-open EMS probe fails too (DOS reads the name from the header per
        ; open). The blob is not kept -> the caller reclaims its bytes.
        mov     byte [cs:header+0Ah], 'X'
        mov     byte [cs:header+0Ch], 'S'
.done:  ret

;----------------------------------------------------------------------------
; ems_reloc_copy (resident _TEXT): relocate blob_ems (incbin'd in this stub's
; _ITEXT) for base = ems_base_off, then copy it to ems_seg:ems_base_off. The
; source sits far above the destination in both placement paths, so the forward
; copy never overwrites a source byte before reading it. Runs from _TEXT (the
; engine copy-down, if any, is already done and never reaches blob_ems).
;----------------------------------------------------------------------------
ems_reloc_copy:
        call    ems_reloc_words
        push    ds
        push    es
        mov     ax, cs
        mov     ds, ax                  ; source segment = this stub (blob_ems)
        mov     si, blob_ems
        mov     es, [cs:ems_seg]
        mov     di, [cs:ems_base_off]
        mov     cx, blob_ems_end - blob_ems
        cld
        rep     movsb
        pop     es
        pop     ds
        ret

; ems_reloc_words: rebase the in-image EMS blob's relocation words for
; ems_base_off. DELTA-based (mirrors cache_reloc_words): the /EMSHIGH pre-pass
; first bases the image at blob_ems to run EMS_OFF_UMAPIN in place, and the
; final placement then re-bases the same words.
ems_reloc_words:
        push    ds
        mov     si, reloc_ems
        mov     cx, (reloc_ems_end - reloc_ems) / 2
        mov     bp, blob_ems
        mov     ax, [cs:ems_base_off]
        sub     ax, [cs:ems_cur_base]   ; delta from the words' current base
        jcxz    .rdone
.rl:    mov     di, [cs:si]             ; reloc[i] = word offset within the blob
        add     di, bp
        add     [cs:di], ax             ; current-base ref -> ems_base_off-based
        add     si, 2
        loop    .rl
.rdone:
        mov     ax, [cs:ems_base_off]
        mov     [cs:ems_cur_base], ax
        pop     ds
        ret
%endif

%ifdef CACHE
;----------------------------------------------------------------------------
; cache_present (resident _TEXT): place the RAM-board caching blob just past the
; engine and ask its INIT probe (offset CACHE_OFF_DETECT, I/O-only bd_detect)
; whether a board is present. KEEP it -- publish the blob's far base in the
; engine's boot header (boot_cache_seg/off @ 8,10) so the engine drives its lazy
; SEED on the first XMS call -- or RECLAIM it (leave boot_cache_seg = 0 so the
; engine never touches caching). The caller adjusts resident-end / the UMB claim
; from cache_kept. eng_entry must already point at the placed engine; CS = this
; stub segment. Caching is tier 1/2 only (tier-exclusive with EMS).
;----------------------------------------------------------------------------
cache_present:
        mov     byte [cs:cache_kept], 0
        cmp     byte [cs:cur_tier], 1
        jb      .done                   ; caching is tier 1/2 only
        cmp     byte [cs:board_flag], 0
        je      .done                   ; board axis: plain engine selected -- no
                                        ; blob, and NO header pokes (the plain
                                        ; engine has no boot_cache fields at 8..13)
        ; caching blob base = engine base + engine extent (r_engend; sel_engend is
        ; clobbered by the engine copy-down by now)
        mov     ax, [cs:eng_entry]
        add     ax, [cs:r_engend]
        mov     [cs:cache_base_off], ax
        mov     ax, [cs:eng_entry+2]
        mov     [cs:cache_seg], ax
        call    cache_reloc_copy        ; relocate blob_cache for that base + place it there
        ; far-call the blob's detect entry: cache_detect_board(tier) -> AX = 0 (no
        ; board) / nonzero (a board answers -> keep the blob resident).
        mov     ax, [cs:cache_base_off]
        add     ax, CACHE_OFF_DETECT
        mov     [cs:cache_det_ptr], ax
        mov     ax, [cs:cache_seg]
        mov     [cs:cache_det_ptr+2], ax
        push    ds
        push    es
        push    cs
        pop     es                      ; ES:BX = resident r_excl_tbl, CX = count
        mov     bx, r_excl_tbl
        xor     cx, cx
        mov     cl, [cs:r_excl_cnt]
        mov     al, [cs:cur_tier]
        cbw                             ; AX = tier (the blob's detect thunk reads AL)
        call    far [cs:cache_det_ptr]
        pop     es
        pop     ds
        test    ax, ax
        jz      .noboard
        ; board found: publish the blob's far base in the engine boot header so the
        ; engine's first-call hook drives the lazy SEED into it.
        push    es
        mov     es, [cs:eng_entry+2]
        mov     bx, [cs:eng_entry]
        mov     ax, [cs:cache_seg]
        mov     [es:bx+14], ax          ; boot_cache_seg
        mov     ax, [cs:cache_base_off]
        mov     [es:bx+16], ax          ; boot_cache_off
        mov     ax, [cs:pin_pool_v]
        mov     [es:bx+18], ax          ; boot_pin_pool (#73: 0 = no board-UMA pin)
        pop     es
        mov     byte [cs:cache_kept], 1
        ret
.noboard:
        ; no board: the blob is not kept (caller reclaims its bytes); the engine
        ; header's boot_cache_seg stays 0, so caching never activates.
.done:  ret

;----------------------------------------------------------------------------
; cache_reloc_copy (resident _TEXT): relocate blob_cache (incbin'd in this stub's
; _ITEXT) for base = cache_base_off, then copy it to cache_seg:cache_base_off.
; Like ems_reloc_copy: the source sits far above the destination in both
; placement paths, so the forward copy never overwrites a source byte first.
;----------------------------------------------------------------------------
cache_reloc_copy:
        call    cache_reloc_words
        push    ds
        push    es
        mov     ax, cs
        mov     ds, ax                  ; source segment = this stub (blob_cache)
        mov     si, blob_cache
        mov     es, [cs:cache_seg]
        mov     di, [cs:cache_base_off]
        mov     cx, blob_cache_end - blob_cache
        cld
        rep     movsb
        pop     es
        pop     ds
        ret

; cache_reloc_words: rebase the in-image blob's relocation words for
; cache_base_off. DELTA-based (adds cache_base_off - cache_cur_base, then
; records the new base) so the blob can be relocated MORE THAN ONCE -- the #73
; UMA-pin pre-pass first bases it at blob_cache to run CACHE_OFF_UMAPIN in
; place, and the final placement then re-bases the same image words.
cache_reloc_words:
        push    ds
        mov     si, reloc_cache
        mov     cx, (reloc_cache_end - reloc_cache) / 2
        mov     bp, blob_cache
        mov     ax, [cs:cache_base_off]
        sub     ax, [cs:cache_cur_base] ; delta from the words' current base
        jcxz    .rdone
.rl:    mov     di, [cs:si]             ; reloc[i] = word offset within the blob
        add     di, bp
        add     [cs:di], ax             ; current-base ref -> cache_base_off-based
        add     si, 2
        loop    .rl
.rdone:
        mov     ax, [cs:cache_base_off]
        mov     [cs:cache_cur_base], ax
        pop     ds
        ret
%endif

%ifdef CHIP
;----------------------------------------------------------------------------
; chip_reloc_words (resident _TEXT): rebase the in-image chip blob's relocation
; words for base = chip_base_off. Mirrors cache_reloc_words, but the chip blob is
; relocated exactly once (run in place at blob_chip, never re-placed), so
; chip_cur_base starts 0 (build-time base) and the delta is simply blob_chip.
;----------------------------------------------------------------------------
chip_reloc_words:
        push    ds
        mov     si, reloc_chip
        mov     cx, (reloc_chip_end - reloc_chip) / 2
        mov     bp, blob_chip
        mov     ax, [cs:chip_base_off]
        sub     ax, [cs:chip_cur_base]      ; delta from the words' current base
        jcxz    .rdone
.rl:    mov     di, [cs:si]                 ; reloc[i] = word offset within the blob
        add     di, bp
        add     [cs:di], ax                 ; current-base ref -> chip_base_off-based
        add     si, 2
        loop    .rl
.rdone:
        mov     ax, [cs:chip_base_off]
        mov     [cs:chip_cur_base], ax
        pop     ds
        ret
%endif

;----------------------------------------------------------------------------
; finalize_low (resident _TEXT): copy the (already-relocated) selected blob down
; to init_base, point eng_entry at it, report resident-end. Runs from _TEXT so
; the copy-down (which overwrites _ITEXT) cannot clobber us. Entry (from do_init,
; DS=CS): SI = source blob offset, CX = byte count, AX = tier ENG_END.
;----------------------------------------------------------------------------
finalize_low:
        mov     [cs:r_engend], ax       ; preserve incoming sel_engend across copy-down & header pokes
        push    es
        mov     bx, cs
        mov     es, bx
        mov     di, init_base           ; compact dest (just past the resident stub)
        cld
        rep     movsb                   ; forward, dest < source -> overlap-safe
        pop     es
        mov     word [cs:eng_entry], init_base
        mov     [cs:eng_entry+2], cs
        ; Seed immutable boot_recl_kb into engine header offset +12 (CR5).
        mov     word [cs:init_base+8], 0
        mov     word [cs:init_base+10], 0
        mov     ax, [cs:boot_recl_kb]
        mov     [cs:init_base+12], ax
%ifdef EMS
        call    ems_present             ; tier-0: place + probe the EMS blob (sets ems_kept + r_ems_end)
%endif
%ifdef CACHE
        call    cache_present           ; tier-1/2: place + probe the caching blob (sets cache_kept)
%endif
        ; Publish INT 2Fh ONLY AFTER engine, EMS/CACHE blobs, and header are 100% ready (HR12)!
        call    hook_2f
        mov     ax, [cs:r_engend]       ; reload: *_present/hook_2f clobbered AX
%ifdef EMS
        cmp     byte [cs:ems_kept], 0
        je      .resend
        add     ax, [cs:r_ems_end]       ; board found -> resident covers the EMS blob; r_ems_end
                                         ; is the level-tailored extent (lean 3.2 drops the 4.0 tail)
.resend:
%endif
%ifdef CACHE
        cmp     byte [cs:cache_kept], 0
        je      .resendc
        add     ax, ENG_END_CACHE_FULL   ; board found -> resident covers the whole caching blob
.resendc:
%endif
        add     ax, init_base           ; resident-end = init_base + tier ENG_END (+EMS/+CACHE)
        les     bx, [cs:rh_off]
        mov     word [es:bx+14], ax
        mov     word [es:bx+16], cs
        ret

;============================================================================
; Init-only (_ITEXT): detect CPU, select the tier blob, place it (UMB or low),
; hook INT 2Fh. Reclaimed by DOS (incl. the unused blobs + reloc tables).
;============================================================================
        segment _ITEXT
init_base:

do_init:
        call    parse_opts              ; /CLAIM= /EXCLUDE= /ADAPTER* /VERIFY (#72)
%ifdef NEED_R_EXCL
        ; Copy excl_cnt / excl_tbl into resident _TEXT so finalize_low copy-down
        ; never clobbers user exclusions before ems_present / cache_present run.
        push    cx
        push    si
        push    di
        push    es
        mov     al, [cs:excl_cnt]
        mov     [cs:r_excl_cnt], al
        mov     ax, cs
        mov     es, ax
        mov     si, excl_tbl
        mov     di, r_excl_tbl
        mov     cx, 8
        cld
        rep     movsw
        pop     es
        pop     di
        pop     si
        pop     cx
%endif
        call    detect_tier             ; AL = 0 (8086) / 1 (286) / 2 (386+)
        mov     [cs:cur_tier], al       ; remember tier (gates INT 15h, CHIP, EMS, CACHE)
        ; Note (CR5): INT 15h AH=88h capture and IVT 15h hook are deferred to the
        ; first non-Version XMS call (xms_entry_tramp) per XMS 3.0 spec!
%ifdef CACHE
        ; Skip CACHE UMA/board probing when user opted out via /CLAIM=0-0 (H11).
        cmp     al, 1
        jb      .noselb                 ; tier 0: caching never applies
        cmp     byte [cs:claim_set], 0
        je      .c_det_go
        push    ax
        mov     ax, [cs:uma_lo]
        cmp     ax, [cs:uma_hi]
        pop     ax
        jae     .noselb                 ; /CLAIM=0-0 opt-out: do not probe boards/UMA
.c_det_go:
        push    ax
        mov     ax, blob_cache
        mov     [cs:cache_base_off], ax
        call    cache_reloc_words       ; rebase the in-image blob (delta-tracked)
        mov     ax, blob_cache + CACHE_OFF_DETECT
        mov     [cs:cache_det_ptr], ax
        mov     ax, cs
        mov     [cs:cache_det_ptr+2], ax
        push    ds
        push    es
        push    cs
        pop     es
        mov     bx, r_excl_tbl
        xor     cx, cx
        mov     cl, [cs:r_excl_cnt]
        mov     al, [cs:cur_tier]
        cbw                             ; AL = tier for the detect thunk
        call    far [cs:cache_det_ptr]
        pop     es
        pop     ds
        test    ax, ax
        jz      .nodetb
        mov     byte [cs:board_flag], 1
.nodetb:
        pop     ax                      ; AL = tier again for select_tier
.noselb:
%endif
        call    select_tier             ; fill sel_* from (AL x board_flag)
        ; Stash the engine extent in RESIDENT _TEXT now, while sel_engend (in _ITEXT)
        ; is still intact. The copy-down + *_reloc_copy overwrite _ITEXT, so the
        ; post-placement resident-end math (finalize_low / *_present) reads r_engend.
        push    ax
        mov     ax, [cs:sel_engend]
        mov     [cs:r_engend], ax
        pop     ax
%ifdef LHTRACE
        push    ax
        mov     al, 074h                ; trace: tier-tailoring active ...
        out     080h, al
        out     0E9h, al
        pop     ax
        out     080h, al                ; ... selected tier number (0/1/2)
        out     0E9h, al
%endif

        ; Load-high is AUTO (#73 promotion, 2026-07-02): always probe for
        ; claimable UMA and relocate high when it verifies; the jz .low below is
        ; the safe fallback. The probe window is conservative (D000..E000,
        ; 55AA-skip, /EXCLUDE= honored); opt out with /CLAIM=0-0 if a rig
        ; misbehaves.
        ; Opt-out via /CLAIM=0-0 (or any empty range uma_lo >= uma_hi): skip all
        ; UMA pinning, CHIP shadow provisioning, and uma_find -> straight to .low.
        mov     ax, [cs:uma_lo]
        cmp     ax, [cs:uma_hi]
        jae     .low

%ifdef CACHE
        cmp     byte [cs:cur_tier], 1
        jb      .nopin                  ; caching (and pinning) is tier 1/2 only
        cmp     byte [cs:board_flag], 0
        je      .nopin                  ; no board (INIT detect): nothing to pin
        mov     ax, blob_cache
        mov     [cs:cache_base_off], ax
        call    cache_reloc_words       ; delta-tracked (already based: no-op)
        mov     ax, blob_cache + CACHE_OFF_UMAPIN
        mov     [cs:cache_det_ptr], ax
        mov     ax, cs
        mov     [cs:cache_det_ptr+2], ax
        push    ds
        push    es
        push    cs
        pop     es
        mov     bx, r_excl_tbl
        xor     cx, cx
        mov     cl, [cs:r_excl_cnt]
        mov     al, [cs:cur_tier]
        cbw                             ; AL = tier (the blob thunk reads AL)
        call    far [cs:cache_det_ptr]
        pop     es
        pop     ds
        test    ax, ax
        jz      .nopin                  ; no board / not pinnable: probe as before
        mov     [cs:pin_pool_v], dx     ; pool pages (installed count minus the 2 pinned)
        and     ax, 0F000h              ; 64 KB board frame base (excludes unmapped W0+W1 from CHIP)
        mov     [cs:pin_frame_v], ax
.nopin:
%endif
%ifdef EMS
        cmp     byte [cs:emshigh_flag], 0
        je      .nemspin
        cmp     byte [cs:cur_tier], 0
        jne     .nemspin                ; the EMS blob is tier-0 only
        mov     ax, blob_ems
        mov     [cs:ems_base_off], ax
        call    ems_reloc_words         ; rebase the in-image blob (delta-tracked)
        mov     ax, blob_ems + EMS_OFF_UMAPIN
        mov     [cs:ems_det_ptr], ax
        mov     ax, cs
        mov     [cs:ems_det_ptr+2], ax
        push    ds
        push    es
        push    cs
        pop     es
        mov     bx, r_excl_tbl
        xor     cx, cx
        mov     cl, [cs:r_excl_cnt]
        xor     ax, ax                  ; AL = tier 0, AH = level cap
        cmp     byte [cs:ems32_flag], 0
        je      .npcap
        mov     ah, 032h                ; /EMS32 /EMSHIGH compose
.npcap: call    far [cs:ems_det_ptr]
        pop     es
        pop     ds
        ; If /EMSHIGH pinned window 3 (C000/D000/E000 frame) and the user did
        ; not pass an explicit /CLAIM=, target uma_find directly at that window!
        test    ax, ax
        jz      .nemspin
        mov     byte [cs:emshigh_pinned], 1
        cmp     byte [cs:claim_set], 0
        jne     .nemspin
        mov     [cs:uma_lo], ax
        add     ax, 0400h               ; 16 KB pinned window
        mov     [cs:uma_hi], ax
.nemspin:
%endif
%ifdef CHIP
        ; --- chipset shadow-RAM UMB pre-pass (#126): tier 1/2 (286+) ONLY!
        ;     NEVER run on tier 0 (8088 PC/XT), where 0x22/0x23 aliases Master
        ;     8259A PIC ports 0x20/0x21 (writing 0x17 issues ICW1!).
        ;     Pass all user /EXCLUDE= slots (BX=excl_tbl, CX=excl_cnt) plus any
        ;     pinned board's 64 KB frame (AX=excl_seg, DX=excl_para) so unmapped
        ;     board windows and excluded adapters are never shadowed over.
        ;     Returns DX = REMP384 reclaimed KB (subtracted from boot_ext_kb_v). ---
        cmp     byte [cs:cur_tier], 1
        jb      .nochip
        mov     ax, blob_chip
        mov     [cs:chip_base_off], ax
        call    chip_reloc_words        ; rebase the in-image blob for base = blob_chip
        mov     ax, blob_chip + CHIP_OFF_PROVISION
        mov     [cs:chip_prov_ptr], ax
        mov     ax, cs
        mov     [cs:chip_prov_ptr+2], ax
        push    ds
        push    es
        xor     ax, ax                  ; excl_seg  = 0 (unless CACHE board present)
        xor     dx, dx                  ; excl_para = 0
%ifdef CACHE
        mov     ax, [cs:pin_frame_v]
        test    ax, ax
        jz      .chip_nofrm
        mov     dx, 1000h               ; reserve full 64 KB board frame (W0..W3)
.chip_nofrm:
%endif
        mov     bx, excl_tbl
        xor     cx, cx
        mov     cl, [cs:excl_cnt]
        call    far [cs:chip_prov_ptr]  ; -> DX:AX = (reclaimed_kb<<16)|blocks
        pop     es
        pop     ds
        ; Record any REMP384/OPTi reclaimed KB so xms_entry_tramp deducts it from
        ; the live INT 15h AH=88h size captured on first non-Version XMS call.
        ; AX == 0FFFFh signals a fatal shadow rollback failure (HR6): skip
        ; uma_find completely so we never claim partially-restored UMA!
        mov     [cs:boot_recl_kb], dx
        cmp     ax, 0FFFFh
        je      .low
.nochip:
%endif
        mov     ax, [cs:sel_engpara]
%ifdef EMS
        cmp     byte [cs:cur_tier], 0
        jne     .epdone
        add     ax, EMS_PARA            ; reserve UMB room for the EMS blob too (tier 0)
.epdone:
%endif
%ifdef CACHE
        cmp     byte [cs:cur_tier], 1
        jb      .cpdone
        cmp     byte [cs:board_flag], 0
        je      .cpdone                 ; no board: no blob will be placed
        add     ax, CACHE_PARA          ; reserve UMB room for the caching blob (tier 1/2)
.cpdone:
%endif
        mov     [cs:eng_para], ax       ; uma_find sizes the run for THIS tier (+EMS/+CACHE)
        call    uma_find                ; -> AX = UMB segment (0 if none)
        test    ax, ax
        jz      .low

        ; --- copy the selected base-0 blob -> UMB:0 (no relocation: offset 0) ---
        push    ds
        mov     bx, cs
        mov     ds, bx
        mov     si, [cs:sel_blob]
        mov     es, ax                  ; UMB segment
        xor     di, di
        mov     cx, [cs:sel_size]
        cld
        rep     movsb
        pop     ds

        ; --- eng_entry -> UMB:0 (seed immutable boot_recl_kb at +12; valid=0) ---
        mov     ax, [cs:umb_seg]
        mov     word [cs:eng_entry], 0
        mov     [cs:eng_entry+2], ax
        mov     es, ax
        mov     word [es:8], 0
        mov     word [es:10], 0
        mov     ax, [cs:boot_recl_kb]
        mov     [es:12], ax             ; immutable boot_recl_kb (CR5)

%ifdef EMS
        call    ems_present             ; tier-0: place + probe the EMS blob in the UMB
%endif
%ifdef CACHE
        call    cache_present           ; tier-1/2: place + probe the caching blob in the UMB
%endif
        ; --- hand the engine the UMB remainder after engine (+EMS/+CACHE if kept) (#74) ---
        mov     ax, [cs:sel_engpara]    ; engine slice (NOT eng_para: that reserved the blob)
%ifdef EMS
        cmp     byte [cs:ems_kept], 0
        je      .umbused
        ; the EMS blob is part of the engine slice, but only its level-tailored
        ; extent (r_ems_end, rounded up to paragraphs) -- lean 3.2 hands the
        ; reclaimed 4.0 tail back as free UMB remainder, not just EMS_PARA worth.
        push    bx
        push    cx
        mov     bx, [cs:r_ems_end]
        add     bx, 15
        mov     cl, 4
        shr     bx, cl                  ; bx = ceil(r_ems_end / 16) paragraphs
        add     ax, bx
        pop     cx
        pop     bx
.umbused:
%endif
%ifdef CACHE
        cmp     byte [cs:cache_kept], 0
        je      .cumbused
        add     ax, CACHE_PARA          ; the whole caching blob is resident in the UMB slice
.cumbused:
%endif
        mov     dx, ax                  ; dx = paragraphs used in the UMB
        mov     ax, [cs:umb_run_para]
        sub     ax, dx                  ; paragraphs left after engine (+EMS)
        jbe     .noumbrem
        mov     es, [cs:umb_seg]
        mov     [es:6], ax              ; boot_umb_para
        mov     ax, [cs:umb_seg]
        add     ax, dx
        mov     [es:4], ax              ; boot_umb_seg = remainder start
.noumbrem:
%ifdef LHTRACE
        mov     al, 06Ah                ; stage: high-placed + header ready, INT 2Fh next
        out     080h, al
        out     0E9h, al
%endif
        ; Publish INT 2Fh ONLY AFTER engine, EMS/CACHE blobs, and UMB header are complete (HR12)!
        call    hook_2f
        ; --- resident-end = init_base: DOS reclaims _ITEXT (engine now in UMA) ---
        les     bx, [cs:rh_off]
        mov     word [es:bx+14], init_base
        mov     word [es:bx+16], cs
        ret

;----------------------------------------------------------------------------
; Low path (the no-claimable-UMA fallback): relocate the selected blob for the
; compact dest (init_base), hook INT 2Fh while _ITEXT is intact, then jump to
; finalize_low (_TEXT) to copy it down + go resident.
;----------------------------------------------------------------------------
.low:
        ; relocate the selected (base-0) blob IN PLACE for dest base = init_base
        mov     si, [cs:sel_reloc]
        mov     cx, [cs:sel_rcount]
        mov     bp, [cs:sel_blob]       ; source blob offset
        jcxz    .relocdone
.pf:
        mov     di, [cs:si]             ; reloc[i] = word offset within the blob
        add     di, bp                  ; -> source location of the word
        add     word [cs:di], init_base ; 0-based ref -> (init_base)-based
        add     si, 2
        loop    .pf
.relocdone:
        mov     si, [cs:sel_blob]       ; source for the copy-down
        mov     cx, [cs:sel_size]       ; byte count
        mov     ax, [cs:sel_engend]     ; resident-end = init_base + this
        jmp     finalize_low            ; -> resident _TEXT (copies down, then hooks INT 2Fh)

;----------------------------------------------------------------------------
; detect_tier: AL = 0 (8086/88) / 1 (286) / 2 (386+). FLAGS bits 12-15 behaviour
; (stuck high = 8086, stuck low = 286, writable = 386+). Caller FLAGS preserved.
;----------------------------------------------------------------------------
detect_tier:
        pushf                           ; preserve caller FLAGS
        pushf
        pop     cx                      ; cx = current FLAGS
        mov     ax, cx
        and     ax, 00FFFh              ; clear bits 12-15 ...
        push    ax
        popf                            ; ... and load them
        pushf
        pop     ax
        and     ax, 0F000h
        cmp     ax, 0F000h              ; still set? -> 8086/88
        je      .t0
        mov     ax, cx
        or      ax, 0F000h              ; try to set bits 12-15 ...
        push    ax
        popf
        pushf
        pop     ax
        and     ax, 0F000h
        jz      .t1                     ; forced to 0 -> 286
        mov     al, 2                   ; writable -> 386+
        jmp     .td
.t1:    mov     al, 1
        jmp     .td
.t0:    xor     al, al
.td:    popf                            ; restore caller FLAGS
        ret

;----------------------------------------------------------------------------
; select_tier: AL = tier -> fill the sel_* vars (blob ptr/size, reloc ptr/count,
; engine extent, engine paragraphs). All values are assembly-time constants.
;----------------------------------------------------------------------------
select_tier:
        cmp     al, 0
        je      .s0
        cmp     al, 1
        je      .s1
        ; tier 2 (386+)
%ifdef CACHE
        cmp     byte [cs:board_flag], 0  ; board axis: x-variant iff a board
        jne     .s2x                     ; answered the INIT detect
%endif
        mov     word [cs:sel_blob],    blob2
        mov     word [cs:sel_size],    blob2_end - blob2
        mov     word [cs:sel_reloc],   reloc2
        mov     word [cs:sel_rcount],  (reloc2_end - reloc2) / 2
        mov     word [cs:sel_engend],  ENG_END2
        mov     word [cs:sel_engpara], (ENG_END2 + 15) / 16
        ret
%ifdef CACHE
.s2x:   mov     word [cs:sel_blob],    blob2x
        mov     word [cs:sel_size],    blob2x_end - blob2x
        mov     word [cs:sel_reloc],   reloc2x
        mov     word [cs:sel_rcount],  (reloc2x_end - reloc2x) / 2
        mov     word [cs:sel_engend],  ENG_END2X
        mov     word [cs:sel_engpara], (ENG_END2X + 15) / 16
        ret
%endif
.s1:
%ifdef CACHE
        cmp     byte [cs:board_flag], 0
        jne     .s1x
%endif
        mov     word [cs:sel_blob],    blob1
        mov     word [cs:sel_size],    blob1_end - blob1
        mov     word [cs:sel_reloc],   reloc1
        mov     word [cs:sel_rcount],  (reloc1_end - reloc1) / 2
        mov     word [cs:sel_engend],  ENG_END1
        mov     word [cs:sel_engpara], (ENG_END1 + 15) / 16
        ret
%ifdef CACHE
.s1x:   mov     word [cs:sel_blob],    blob1x
        mov     word [cs:sel_size],    blob1x_end - blob1x
        mov     word [cs:sel_reloc],   reloc1x
        mov     word [cs:sel_rcount],  (reloc1x_end - reloc1x) / 2
        mov     word [cs:sel_engend],  ENG_END1X
        mov     word [cs:sel_engpara], (ENG_END1X + 15) / 16
        ret
%endif
.s0:    mov     word [cs:sel_blob],    blob0
        mov     word [cs:sel_size],    blob0_end - blob0
        mov     word [cs:sel_reloc],   reloc0
        mov     word [cs:sel_rcount],  (reloc0_end - reloc0) / 2
        mov     word [cs:sel_engend],  ENG_END0
        mov     word [cs:sel_engpara], (ENG_END0 + 15) / 16
        ret

sel_blob    dw  0
sel_size    dw  0
sel_reloc   dw  0
sel_rcount  dw  0
sel_engend  dw  0
sel_engpara dw  0

; (hook_2f moved to resident _TEXT so finalize_low calls it AFTER copy-down, HR12)

;----------------------------------------------------------------------------
; uma_find: scan UMA_LO..UMA_HI for [cs:eng_para] contiguous RAM paragraphs,
; verified by a write/read/restore probe. Returns AX = run-start segment (0 if
; none) and stores it in umb_seg; records the full run length in umb_run_para
; (#74). ROM/unwritable paragraphs break the run. Each probe is bracketed
; CLI/STI. 55 AA option ROMs (#71) and /EXCLUDE= windows (#72) are skipped.
;----------------------------------------------------------------------------
uma_find:
        push    bx
        push    cx
        push    dx
        push    es
        mov     word [cs:umb_seg], 0
        mov     bx, [cs:uma_lo]
        mov     dx, bx                  ; current run start
        xor     cx, cx                  ; contiguous good paragraphs
.scan:
        cmp     bx, [cs:uma_hi]
        jae     .none
        ; Check up to EXCL_MAX (/EXCLUDE= / /ADAPTERRAM= / /ADAPTERROM=) windows
        push    si
        push    cx
        xor     cx, cx
        mov     cl, [cs:excl_cnt]
        jcxz    .excl_done
        mov     si, excl_tbl
.excl_lp:
        cmp     bx, [cs:si]             ; bx < excl.lo?
        jb      .excl_nx
        cmp     bx, [cs:si+2]           ; bx >= excl.hi?
        jae     .excl_nx
        mov     ax, [cs:si+2]           ; hit excluded window: AX = excl.hi
        pop     cx
        pop     si
        cmp     word [cs:umb_seg], 0
        jne     .lockrun
        mov     bx, ax
        mov     dx, bx
        xor     cx, cx
        jmp     .scan
.excl_nx:
        add     si, 4
        loop    .excl_lp
.excl_done:
        pop     cx
        pop     si
.noexcl:
        test    bx, 007Fh               ; 2 KB-aligned? (option ROMs sit there)
        jnz     .probe
        mov     es, bx
        cmp     word [es:0], 0AA55h     ; option-ROM signature
        jne     .probe
%ifdef LHTRACE
        mov     al, 055h
        out     080h, al
        out     0E9h, al
        mov     al, bh
        out     080h, al
        out     0E9h, al
%endif
        mov     al, [es:2]              ; ROM size in 512-byte blocks
        xor     ah, ah
        push    cx                      ; preserve live UMB run paragraph count!
        mov     cl, 5
        shl     ax, cl                  ; x 32 paragraphs (512/16)
        pop     cx
        jnz     .skiprom
        mov     ax, 0020h
.skiprom:
        cmp     word [cs:umb_seg], 0
        jne     .lockrun
        add     bx, ax
        jc      .none                   ; prevent 16-bit wrap into IVT 0000:0000!
        mov     dx, bx
        xor     cx, cx
        jmp     .scan
.probe:
        mov     es, bx
        cli
        mov     al, [es:0]
        mov     ah, al
        mov     byte [es:0], 055h
        cmp     byte [es:0], 055h
        jne     .bad
        mov     byte [es:0], 0AAh
        cmp     byte [es:0], 0AAh
        jne     .bad
        cmp     byte [cs:verify_flag], 0
        je      .vdone
        mov     byte [es:0], 055h
        cmp     byte [es:0], 055h
        jne     .bad
        mov     byte [es:0], 0AAh
        cmp     byte [es:0], 0AAh
        jne     .bad
.vdone:
        mov     [es:0], ah              ; restore
        sti
        inc     cx
        cmp     word [cs:umb_seg], 0    ; run start already locked?
        jne     .grow
        cmp     cx, [cs:eng_para]       ; run big enough for THIS tier's engine?
        jb      .grow
        mov     [cs:umb_seg], dx        ; lock the run start
.grow:
        inc     bx
        jz      .none                   ; prevent 16-bit wrap past 0xFFFF
        jmp     .scan
.bad:
        mov     [es:0], ah              ; restore (best effort)
        sti
        cmp     word [cs:umb_seg], 0
        jne     .lockrun
        inc     bx
        jz      .none
        mov     dx, bx
        xor     cx, cx
        jmp     .scan
.lockrun:
        mov     [cs:umb_run_para], cx   ; full run length (engine slice + remainder)
        mov     ax, [cs:umb_seg]
        jmp     .ret
.none:
        cmp     word [cs:umb_seg], 0
        jne     .lockrun
        xor     ax, ax
.ret:
        pop     es
        pop     dx
        pop     cx
        pop     bx
        ret

EXCL_MAX     equ 4
umb_seg      dw 0
umb_run_para dw 0               ; full length of the claimed run (engine + UMB remainder, #74)
eng_para     dw 0               ; selected tier's engine paragraphs (set by do_init, #77)
uma_lo       dw UMA_LO          ; scan floor (default; /CLAIM= overrides)
uma_hi       dw UMA_HI          ; scan ceiling (default; /CLAIM= overrides)
excl_cnt     db 0               ; number of active /EXCLUDE= / /ADAPTER* windows (0..EXCL_MAX)
             db 0
excl_tbl     times (EXCL_MAX * 2) dw 0  ; (lo, hi) pairs
verify_flag  db 0               ; /VERIFY: extra probe pass
claim_set    db 0               ; 1 iff user explicitly passed /CLAIM=

;----------------------------------------------------------------------------
; parse_opts (#72): scan the DEVICE= command line for /CLAIM=lo-hi, /EXCLUDE=lo-
; hi, /ADAPTERRAM=lo-hi, /ADAPTERROM=lo-hi, /VERIFY.
;----------------------------------------------------------------------------
parse_opts:
        push    ds
        push    si
        les     bx, [cs:rh_off]
        mov     si, [es:bx+012h]        ; command-line offset
        mov     ax, [es:bx+014h]        ; command-line segment
        mov     ds, ax
.scan:
        lodsb
        test    al, al
        jz      .done
        cmp     al, 00Dh
        je      .done
        cmp     al, 00Ah
        je      .done
        cmp     al, '/'
        jne     .scan
        mov     di, kw_claim
        call    kw_try
        jc      .o_claim
        mov     di, kw_exclude
        call    kw_try
        jc      .o_excl
        mov     di, kw_adapterram
        call    kw_try
        jc      .o_excl
        mov     di, kw_adapterrom
        call    kw_try
        jc      .o_excl
        mov     di, kw_verify
        call    kw_try
        jc      .o_verify
%ifdef EMS
        ; NB: EMSHIGH before EMS32 before any future bare "EMS" keyword --
        ; kw_try matches a prefix, so longer keywords must be tried first.
        mov     di, kw_emshigh
        call    kw_try
        jc      .o_emshigh
        mov     di, kw_ems32
        call    kw_try
        jc      .o_ems32
%endif
        jmp     .scan
.o_claim:
        call    parse_range
        jnc     .scan
        ; Allow explicit /CLAIM=0-0 opt-out; otherwise require UMA floor >= A000h
        ; and non-inverted range (cx <= dx) so short hex like D00-E000 can never
        ; scan or overwrite conventional DOS memory.
        test    cx, cx
        jnz     .o_claim_chk
        test    dx, dx
        jz      .o_claim_ok             ; /CLAIM=0-0 -> opt out of load-high
        jmp     .scan                   ; /CLAIM=0-XXXX -> invalid, ignore
.o_claim_chk:
        cmp     cx, 0A000h
        jb      .scan                   ; below UMA -> invalid, ignore
        cmp     dx, cx
        jbe     .scan                   ; empty or inverted range -> invalid, ignore (MR2)
.o_claim_ok:
        mov     [cs:uma_lo], cx
        mov     [cs:uma_hi], dx
        mov     byte [cs:claim_set], 1
        jmp     .scan
.o_excl:
        call    parse_range
        jnc     .scan
        cmp     dx, cx
        jbe     .scan                   ; ignore empty/inverted exclusion
        push    bx
        xor     bh, bh
        mov     bl, [cs:excl_cnt]
        cmp     bl, EXCL_MAX
        jae     .o_excl_full
        inc     byte [cs:excl_cnt]
        shl     bx, 1
        shl     bx, 1
        mov     [cs:excl_tbl+bx],   cx
        mov     [cs:excl_tbl+bx+2], dx
.o_excl_full:
        pop     bx
        jmp     .scan
.o_verify:
        mov     byte [cs:verify_flag], 1
        jmp     .scan
%ifdef EMS
.o_emshigh:
        mov     byte [cs:emshigh_flag], 1   ; /EMSHIGH: one-page pin, driver high
        jmp     .scan
.o_ems32:
        mov     byte [cs:ems32_flag], 1     ; /EMS32: force lean 3.2 residency
        jmp     .scan
%endif
.done:
%ifdef LHTRACE
        ; parse_opts postcard: 50h then uma_lo/hi, excl_lo/hi high bytes +
        ; verify_flag. Dual-port like the other LHTRACE blocks -- 0E9h is
        ; QEMU's debugcon only; 080h is what a POST-card capture sees.
        mov     al, 050h
        out     080h, al
        out     0E9h, al
        mov     al, [cs:uma_lo+1]
        out     080h, al
        out     0E9h, al
        mov     al, [cs:uma_hi+1]
        out     080h, al
        out     0E9h, al
        mov     al, [cs:excl_tbl+1]
        out     080h, al
        out     0E9h, al
        mov     al, [cs:excl_tbl+3]
        out     080h, al
        out     0E9h, al
        mov     al, [cs:verify_flag]
        out     080h, al
        out     0E9h, al
%endif
        pop     si
        pop     ds
        ret

; kw_try: ds:si = text, cs:di = uppercase NUL-terminated keyword. On match, si is
; advanced past the keyword and CF=1; on mismatch si is unchanged and CF=0.
kw_try:
        push    si
.kc:
        mov     al, [cs:di]
        test    al, al
        jz      .kyes
        mov     ah, [si]
        cmp     ah, 'a'
        jb      .kup
        cmp     ah, 'z'
        ja      .kup
        sub     ah, 020h
.kup:
        cmp     al, ah
        jne     .kno
        inc     si
        inc     di
        jmp     .kc
.kyes:
        add     sp, 2                   ; drop saved si (keep it advanced)
        stc
        ret
.kno:
        pop     si
        clc
        ret

; parse_range: ds:si -> "=HHHH-HHHH" (1-4 hex digits per seg, so /CLAIM=0-0 works).
; Never consumes CR/LF/NUL on mismatch so .scan never overruns into next CONFIG.SYS line.
parse_range:
        cmp     byte [si], '='
        jne     .rno
        inc     si
        call    parse_hex4
        jnc     .rno
        mov     cx, bx
        cmp     byte [si], '-'
        jne     .rno
        inc     si
        call    parse_hex4
        jnc     .rno
        mov     dx, bx
        stc
        ret
.rno:
        clc
        ret

; parse_hex4: ds:si -> 1..4 hex digits -> bx, CF=1 if ok, si advanced.
; Rejects >4 hex digits (e.g. D000-E0000) instead of silently truncating (MR2).
parse_hex4:
        push    cx
        xor     cx, cx                  ; digit count (1..4)
        xor     bx, bx
.h4:
        mov     al, [si]
        call    hexval
        jnc     .h4end
        shl     bx, 1
        shl     bx, 1
        shl     bx, 1
        shl     bx, 1
        or      bl, al
        inc     si
        inc     cx
        cmp     cx, 4
        jb      .h4
        ; Reject 5th consecutive hex digit (oversized segment value)
        mov     al, [si]
        call    hexval
        jc      .h4bad_pop
.h4end:
        test    cx, cx
        pop     cx
        jz      .h4bad
        stc
        ret
.h4bad_pop:
        pop     cx
.h4bad:
        clc
        ret

; hexval: al = char -> al = 0..15 + CF=1 if hex digit, else CF=0.
hexval:
        cmp     al, '0'
        jb      .hno
        cmp     al, '9'
        jbe     .h09
        cmp     al, 'a'
        jb      .hAF
        cmp     al, 'f'
        ja      .hno
        sub     al, 020h
.hAF:
        cmp     al, 'A'
        jb      .hno
        cmp     al, 'F'
        ja      .hno
        sub     al, 'A'-10
        stc
        ret
.h09:
        sub     al, '0'
        stc
        ret
.hno:
        clc
        ret

kw_claim      db "CLAIM",0
kw_exclude    db "EXCLUDE",0
kw_adapterram db "ADAPTERRAM",0
kw_adapterrom db "ADAPTERROM",0
kw_verify     db "VERIFY",0
%ifdef EMS
kw_emshigh    db "EMSHIGH",0
kw_ems32      db "EMS32",0
%endif

;--- the per-tier base-0 engine blobs + reloc tables (init-only) ---
        align   2
reloc0: incbin  "reloc_t0.bin"
reloc0_end:
        align   2
reloc1: incbin  "reloc_t1.bin"
reloc1_end:
        align   2
reloc2: incbin  "reloc_t2.bin"
reloc2_end:
        align   2
blob0:  incbin  "eng_t0.bin"
blob0_end:
        align   2
blob1:  incbin  "eng_t1.bin"
blob1_end:
        align   2
blob2:  incbin  "eng_t2.bin"
blob2_end:

%ifdef CACHE
;--- board-flavored tier-1/2 engines (the board axis of tier-tailoring): the
;    stub composes plain vs x-variant from the INIT board-detect result, so a
;    board-less machine never carries the engine-side board seam (~4 KB) and a
;    board machine gets it -- the JIT principle applied to the second axis. ---
        align   2
reloc1x: incbin "reloc_t1x.bin"
reloc1x_end:
        align   2
reloc2x: incbin "reloc_t2x.bin"
reloc2x_end:
        align   2
blob1x: incbin  "eng_t1x.bin"
blob1x_end:
        align   2
blob2x: incbin  "eng_t2x.bin"
blob2x_end:
%endif
%ifdef EMS
;--- the separate tier-0 EMS blob + reloc table (init-only; placed only when a
;    board is found, else reclaimed with the rest of _ITEXT) ---
        align   2
reloc_ems: incbin "reloc_ems.bin"
reloc_ems_end:
        align   2
blob_ems:  incbin "eng_ems.bin"
blob_ems_end:
%endif

%ifdef CACHE
;--- the separate RAM-board caching blob + reloc table (init-only; placed only
;    when a board is found on tier 1/2, else reclaimed with the rest of _ITEXT) ---
        align   2
reloc_cache: incbin "reloc_cache.bin"
reloc_cache_end:
        align   2
blob_cache:  incbin "eng_cache.bin"
blob_cache_end:
%endif

%ifdef CHIP
;--- the chipset shadow-RAM UMB blob + reloc table (#126; init-only, run IN PLACE
;    before uma_find on every machine, then reclaimed with the rest of _ITEXT) ---
        align   2
reloc_chip: incbin "reloc_chip.bin"
reloc_chip_end:
        align   2
blob_chip:  incbin "eng_chip.bin"
blob_chip_end:
%endif
