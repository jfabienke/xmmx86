;============================================================================
; chip_head.asm - entry head for the SEPARATE chipset shadow-RAM UMB blob (#126)
;
; The chipset UMB provisioner (task #126) is built as its own base-0 raw-bin blob
; (chipset_umb + the ck286 chipset detect/shadow + the umamap classifier), like
; the EMS and CACHE blobs. UNLIKE those, chipset UMB is a BASE capability -- any
; tier, no add-in board -- so the low stub runs it on every machine BEFORE
; uma_find; ck286_detect() no-ops (returns 0) on a machine with no recognized
; shadow-RAM chipset, so the pre-pass is harmless there. The blob is INIT-only:
; it runs IN PLACE in the stub's _ITEXT image (relocated once for base=blob_chip),
; is never made resident, and is reclaimed with the rest of _ITEXT after INIT --
; so it costs ZERO resident bytes.
;
; Fixed entry offset at the blob base (an ABI, like ems_head.asm / cache_head.asm):
;   offset 0  CHIP_OFF_PROVISION - detect chipset + shadow-enable empty UMA blocks
;============================================================================
        bits 16
        cpu  8086                       ; base capability: ck286 detect is 8086-safe I/O

        segment _TEXT  public class=CODE     use16
        segment _ITEXT public class=ITEXT    use16
        segment _DATA  public class=DATA     use16
        segment _BSS   public class=BSS      use16
        segment _CTAIL public class=CODEINIT use16
        group DGROUP _TEXT _ITEXT _DATA _BSS

        segment _TEXT

        extern chipset_umb_provision_   ; unsigned int chipset_umb_provision(uint excl_seg, uint excl_para)
        extern chipset_umb_reclaimed_kb_; unsigned int chipset_umb_reclaimed_kb(void)
        extern chipset_umb_add_excl_    ; void chipset_umb_add_excl(uint lo, uint hi)
        extern chipset_umb_clear_excl_  ; void chipset_umb_clear_excl(void)

;----------------------------------------------------------------------------
; Entry table at the blob base (offset 0). `strict near` forces the 3-byte E9
; form so CHIP_OFF_PROVISION stays a deterministic byte offset.
;----------------------------------------------------------------------------
chip_blob_base:
        jmp     strict near chip_provision_thunk   ; offset 0 (CHIP_OFF_PROVISION)

;----------------------------------------------------------------------------
; chip_provision_thunk: the stub far-calls this at INIT -- BEFORE uma_find -- with
;   AX = excl_seg, DX = excl_para (board frame to reserve; 0/0 = none),
;   BX = offset of excl_tbl in CS (stub segment = blob segment),
;   CX = excl_cnt (0..4 user /EXCLUDE= / /ADAPTER* ranges).
; Runs on a 1536-byte private stack (PCI BIOS Spec v2.1 requires up to 1 KB
; stack for INT 1Ah!). Returns DX:AX = (reclaimed_kb << 16) | blocks_enabled.
;----------------------------------------------------------------------------
chip_provision_thunk:
        pushf
        cli
        cld
        push    bp                              ; preserve Watcom/caller BP
        mov     [cs:chip_excl_seg], ax          ; stash args before AX/stack reuse
        mov     [cs:chip_excl_para], dx
        mov     [cs:chip_etbl_off], bx
        mov     [cs:chip_etbl_cnt], cx
        mov     [cs:chip_isave_ss], ss
        mov     [cs:chip_isave_sp], sp
        mov     bp, sp
        mov     dx, [bp+2]                      ; saved caller FLAGS (above pushed BP)
        mov     ax, cs
        mov     ss, ax
        mov     sp, chip_init_stack_top
        mov     ds, ax
        mov     es, ax
        test    dh, 02h
        jz      .nosti
        sti
.nosti:
        call    chipset_umb_clear_excl_
        mov     cx, [chip_etbl_cnt]
        jcxz    .noexcl
        mov     si, [chip_etbl_off]
.exlp:
        push    cx
        push    si
        mov     ax, [si]                        ; excl lo (in same CS segment)
        mov     dx, [si+2]                      ; excl hi
        call    chipset_umb_add_excl_
        pop     si
        pop     cx
        add     si, 4
        loop    .exlp
.noexcl:
        mov     ax, [chip_excl_seg]             ; arg1 = excl_seg (Watcom: AX)
        mov     dx, [chip_excl_para]            ; arg2 = excl_para (Watcom: DX)
        call    chipset_umb_provision_          ; -> AX = blocks provisioned
        push    ax
        call    chipset_umb_reclaimed_kb_       ; -> AX = REMP384 reclaimed KB (0 or 384)
        mov     dx, ax                          ; DX = reclaimed_kb
        pop     ax                              ; AX = blocks provisioned
        cli
        mov     ss, [chip_isave_ss]
        mov     sp, [chip_isave_sp]
        pop     bp
        popf
        retf

;----------------------------------------------------------------------------
; Blob BSS (emitted inside eng_chip.bin thanks to _CTAIL in CODEINIT below, so
; DOS load-size checks and the 64 KB build check cover chip_init_stack_top!).
;----------------------------------------------------------------------------
        segment _BSS
        alignb 2
; Place chip_init_stack FIRST and saved caller SS/SP/args ABOVE stack top so
; downward stack growth can NEVER overwrite chip_isave_ss/sp (CR3).
; PCI BIOS 2.1 §3.1 requires 1024 B net stack; chipset_umb locals live in _BSS
; (~40 B frame) -> 1280 B leaves >1200 B net headroom for INT 1Ah!
%ifdef PCI_CHIP
chip_init_stack:    resb 1280
%else
chip_init_stack:    resb 512
%endif
chip_init_stack_top:
chip_excl_seg:      resw 1
chip_excl_para:     resw 1
chip_etbl_off:      resw 1
chip_etbl_cnt:      resw 1
chip_isave_ss:      resw 1
chip_isave_sp:      resw 1

        segment _CTAIL
        dw      0                               ; forces wlink to emit _BSS into eng_chip.bin
