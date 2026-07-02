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

        segment _TEXT  public class=CODE  use16
        segment _ITEXT public class=ITEXT use16
        segment _DATA  public class=DATA  use16
        segment _BSS   public class=BSS   use16
        group DGROUP _TEXT _ITEXT _DATA _BSS

        segment _TEXT

        extern chipset_umb_provision_   ; chipset_umb.c
                                        ; unsigned int chipset_umb_provision(uint excl_seg, uint excl_para)

;----------------------------------------------------------------------------
; Entry table at the blob base (offset 0). `strict near` forces the 3-byte E9
; form so CHIP_OFF_PROVISION stays a deterministic byte offset.
;----------------------------------------------------------------------------
chip_blob_base:
        jmp     strict near chip_provision_thunk   ; offset 0 (CHIP_OFF_PROVISION)

;----------------------------------------------------------------------------
; chip_provision_thunk: the stub far-calls this at INIT -- BEFORE uma_find -- with
; AX = excl_seg, DX = excl_para (a live bank-switch board frame to reserve; 0/0 =
; none). Runs on the blob's private stack (small-model C needs SS=DS=blob seg);
; the args are stashed before AX is reused for the stack switch, then reloaded
; into the Watcom register-ABI arg slots (AX, DX). Returns AX = blocks shadow-
; enabled. I/O + memory pokes only, no mover, no manager state -> CONFIG.SYS-safe.
;----------------------------------------------------------------------------
chip_provision_thunk:
        mov     [cs:chip_excl_seg], ax          ; stash args before AX/stack reuse
        mov     [cs:chip_excl_para], dx
        mov     [cs:chip_isave_ss], ss
        mov     [cs:chip_isave_sp], sp
        mov     ax, cs
        cli
        mov     ss, ax
        mov     sp, chip_init_stack_top
        sti
        mov     ds, ax
        mov     es, ax
        mov     ax, [cs:chip_excl_seg]          ; arg1 = excl_seg (Watcom: AX)
        mov     dx, [cs:chip_excl_para]         ; arg2 = excl_para (Watcom: DX)
        call    chipset_umb_provision_
        cli
        mov     ss, [cs:chip_isave_ss]
        mov     sp, [cs:chip_isave_sp]
        sti
        retf                                    ; AX = blocks provisioned

;----------------------------------------------------------------------------
; Blob BSS (NOT zeroed -- every field is written before it is read, the same
; discipline the EMS/CACHE blobs rely on). A private stack for the C call.
;----------------------------------------------------------------------------
        segment _BSS
        alignb 2
chip_excl_seg:      resw 1
chip_excl_para:     resw 1
chip_isave_ss:      resw 1
chip_isave_sp:      resw 1
chip_init_stack:    resb 512
chip_init_stack_top:
