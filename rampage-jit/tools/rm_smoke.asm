;============================================================================
; tools/rm_smoke.asm - Hardened real-mode 16-bit QEMU test for XMMX86.SYS
;
; Boots directly as a raw 1.44 MB floppy image in `qemu-system-i386`:
;   Sector 0 (512 B): loads stage-2 harness to 0000:7E00 and XMMX86.SYS to
;                     2000:0000 (up to 64 KB = 128 sectors).
;   Harness (0000:7E00) with caller SS=5000h (!= driver CS=2000h!):
;     1. Saves original BIOS IVT 15h & 2Fh, installs INT 21h (25h/35h) & INT 3.
;     2. C6 + MR2 (isolated): Tests EACH of 3 malformed /CLAIM= args separately
;        on a fresh 3000h copy (D00-E000, D000-E0000, D000-D000), verifying
;        0D00:0000 == 0xCAFE AND low-load fallback (no bogus UMB claim), then
;        restoring original BIOS IVT 15h & 2Fh after each!
;     3. Main low-load install at 2000:0000 with /CLAIM=0-0.
;     4. C2 + reclaim poison: Verifies rh_end_seg==2000h, rh_end_off>=3800h,
;        and POISONS [2000:rh_end_off .. 2000:FFFF] with 0xCC (INT 3) before
;        any XMS call to prove nothing ever executes reclaimed _ITEXT!
;     5. ABI: Verifies INT 2Fh 4300h/4310h returns ES == 2000h + EB 03 90 90 90;
;        aborts immediately on failure.
;     6. CR5: Verifies IVT 15h vector is STILL untouched BIOS orig_15 after
;        DEVICE= INIT AND after XMS AH=00h (SS!=CS, BP/SI/DI canaries kept)!
;     7. CR5 + CR1 + H5:
;          - First AH=09h alloc: IMMEDIATELY verifies IVT 15h is now hooked to
;            seg 2000h and INT 15h/88h returns AX=0, CF=0 (MR7!).
;          - Allocates remaining 31 handles (32/32 full; 33rd fails BL=A1h).
;          - Cold first-Move OOB (H1:1024 len 16 -> AX=0, BL=A6h), then reads
;            adjacent H2[0..15] and proves it was NOT overwritten by the
;            self-test pattern (55 AA 01 FE ...)!
;          - Overlapping Move H1:0 -> H1:16 len 32 with 32/32 handles occupied
;            -> byte-exact verification!
;     8. C1 + H9 + HR4:
;          - 32-bit super-fn AH=88h (.d32, SS!=CS, DI/BP canaries).
;          - IF=0 preserved across real metadata call AH=08h.
;          - Alloc 64 KB + Lock (>=0x110000) + 8 KB (2x4K) unreal Move using
;            dedicated 4000:0000 -> H -> 4200:0000 buffers, verifying BOTH
;            32-bit GDTR base (0x01234560) AND limit (0x0017) AND all 8,192 B!
;          - Unlock + Free preserving BP/SI/DI canaries after each!
;
; Outputs PASS/FAIL lines to QEMU debugcon (0xE9) and exits via 0xF4.
;============================================================================
        bits 16
        cpu  386
        org  0x7C00

boot_start:
        cli
        xor     ax, ax
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        mov     sp, 0x7C00
        mov     [boot_drv], dl
        sti

        ; Load 8 sectors (4 KB) of harness from LBA 1 -> 0000:7E00
        mov     ax, 0x0208
        mov     cx, 0x0002
        mov     dh, 0
        mov     dl, [boot_drv]
        mov     bx, 0x7E00
        int     13h
        jc      boot_err

        ; Load 128 sectors (64 KB) of XMMX86.SYS starting at LBA 9 -> 2000:0000
        mov     word [cur_lba], 9
        mov     word [cur_seg], 0x2000
        mov     word [rem_sec], 128
.ld_lp:
        cmp     word [rem_sec], 0
        je      .ld_done
        mov     ax, [cur_lba]
        xor     dx, dx
        mov     bx, 18
        div     bx
        mov     cl, dl
        inc     cl
        mov     dh, al
        and     dh, 1
        shr     ax, 1
        mov     ch, al
        mov     dl, [boot_drv]
        mov     es, [cur_seg]
        xor     bx, bx
        mov     ax, 0x0201
        int     13h
        jc      boot_err
        inc     word [cur_lba]
        add     word [cur_seg], 0x0020
        dec     word [rem_sec]
        jmp     .ld_lp
.ld_done:
        jmp     0x0000:0x7E00

boot_err:
        mov     dx, 0x00E9
        mov     al, '!'
        out     dx, al
        mov     dx, 0x00F4
        mov     al, 1
        out     dx, al
        cli
        hlt

boot_drv db 0
cur_lba  dw 0
cur_seg  dw 0
rem_sec  dw 0

        times 510 - ($ - $$) db 0
        dw      0xAA55

;============================================================================
; Stage 2 Harness at 0000:7E00 (LBA 1..8 = 4096 bytes)
;============================================================================
harness_start:
        cli
        xor     ax, ax
        mov     ds, ax
        mov     es, ax
        ; Caller SS = 0x5000 != Driver CS = 0x2000 (tests C1!)
        mov     ax, 0x5000
        mov     ss, ax
        mov     sp, 0xFF00

        ; Save original BIOS IVT 15h & 2Fh before ANY driver runs (MR7!)
        mov     ax, [0x15*4]
        mov     [orig_15], ax
        mov     ax, [0x15*4+2]
        mov     [orig_15+2], ax
        mov     ax, [0x2F*4]
        mov     [orig_2f], ax
        mov     ax, [0x2F*4+2]
        mov     [orig_2f+2], ax

        ; Install minimal INT 21h (AH=25h/35h) and INT 3 trap (catches poisoned _ITEXT!)
        mov     word [0x21*4], int21_shim
        mov     word [0x21*4+2], 0
        mov     word [0x03*4], int3_trap
        mov     word [0x03*4+2], 0
        sti

        mov     si, msg_banner
        call    ser_puts

        ; --- TEST 1: C6 + MR2: distinguishable malformed /CLAIM= checks ---
        ; 1a) Bare /CLAIM=D00-E000: must NOT touch 0D00:0000
        mov     si, cmd_bad_bare
        call    test_bad_claim_bare
        jc      .c6_fail
        ; 1b-d) Valid writable /CLAIM=B800-C000 (32 KB VGA text RAM in QEMU!)
        ;       followed by each malformed /CLAIM= variant: if rejected, driver
        ;       loads HIGH into B800:0000 (rh_end_off < 1000h); if erroneously
        ;       accepted, driver falls back LOW or corrupts 0D00:0000 -> FAIL!
        mov     si, cmd_bad_1           ; /CLAIM=B800-C000 /CLAIM=D00-E000
        call    test_bad_claim_high
        jc      .c6_fail
        mov     si, cmd_bad_2           ; /CLAIM=B800-C000 /CLAIM=D000-E0000
        call    test_bad_claim_high
        jc      .c6_fail
        mov     si, cmd_bad_3           ; /CLAIM=B800-C000 /CLAIM=D000-D000
        call    test_bad_claim_high
        jc      .c6_fail
        mov     si, msg_c6_ok
        call    ser_puts
        jmp     .t2
.c6_fail:
        mov     si, msg_c6_fail
        call    ser_puts
        inc     word [fail_cnt]

.t2:
        ; Ensure BIOS IVT 15h & 2Fh are clean before main 2000h test
        call    restore_bios_ivt

        ; --- Main low-load install at 2000:0000 with /CLAIM=0-0 ---
        mov     word [rh_cmd_off], cmd_low
        mov     word [rh_cmd_seg], 0
        mov     word [rh_end_off], 0
        mov     word [rh_end_seg], 0
        mov     ax, 0x2000
        call    call_driver_init

        ; --- TEST 2: C2 exact resident-end (>= MIN_RES_END) + poison tail 0xCC ---
%ifndef MIN_RES_END
%define MIN_RES_END 0x3BE0
%endif
        cmp     word [rh_end_seg], 0x2000
        jne     .c2_fail
        cmp     word [rh_end_off], MIN_RES_END
        jb      .c2_fail
        ; Simulate DOS reclaiming [2000:rh_end_off .. 2000:FFFF] by filling 0xCC (INT 3)
        push    es
        mov     ax, 0x2000
        mov     es, ax
        mov     di, [rh_end_off]
        xor     cx, cx
        sub     cx, di
        mov     al, 0xCC
        cld
        rep     stosb
        pop     es
        mov     si, msg_c2_ok
        call    ser_puts
        jmp     .t3
.c2_fail:
        mov     si, msg_c2_fail
        call    ser_puts
        inc     word [fail_cnt]
        jmp     .done

.t3:
        ; --- TEST 3: INT 2Fh 4300h/4310h MUST return ES == 2000h + EB 03 90 90 90 ---
        mov     ax, 0x4300
        int     2Fh
        cmp     al, 0x80
        jne     .abi_fail
        mov     ax, 0x4310
        int     2Fh
        mov     [xms_fp], bx
        mov     [xms_fp+2], es
        mov     ax, es
        cmp     ax, 0x2000
        jne     .abi_fail
        cmp     word [es:bx], 0x03EB
        jne     .abi_fail
        cmp     word [es:bx+2], 0x9090
        jne     .abi_fail
        cmp     byte [es:bx+4], 0x90
        jne     .abi_fail
        mov     si, msg_abi_ok
        call    ser_puts
        jmp     .t4
.abi_fail:
        mov     si, msg_abi_fail
        call    ser_puts
        inc     word [fail_cnt]
        jmp     .done

.t4:
        ; --- TEST 4: CR5 IVT 15h untouched after INIT AND after XMS AH=00h,
        ;     AND cold AH=00h preserves ALL upper 16-bit halves EAX..EBP[31:16]
        ;     even when firmware INT 15h/88h clobbers them! ---
        mov     ax, [0x15*4]
        cmp     ax, [orig_15]
        jne     .cr5pre_fail
        mov     ax, [0x15*4+2]
        cmp     ax, [orig_15+2]
        jne     .cr5pre_fail
        ; Temporarily hook INT 15h with firmware-clobbering stub (CR5!)
        cli
        mov     word [0x15*4], int15_clobber
        mov     word [0x15*4+2], 0
        sti
        mov     eax, 0x11110000
        mov     ebx, 0x22220000
        mov     ecx, 0x33334444
        mov     edx, 0x55550000
        mov     esi, 0x66662345
        mov     edi, 0x77773456
        mov     ebp, 0x88881234
        call    far [xms_fp]
        ; Check all 7 full 32-bit registers before touching them
        cmp     eax, 0x11110300
        jne     .cr5pre_restore_fail
        cmp     ebx, 0x22220301
        jne     .cr5pre_restore_fail
        cmp     ecx, 0x33334444
        jne     .cr5pre_restore_fail
        cmp     edx, 0x55550001         ; 8M QEMU -> HMA exists, EDX[31:16] intact
        jne     .cr5pre_restore_fail
        cmp     esi, 0x66662345
        jne     .cr5pre_restore_fail
        cmp     edi, 0x77773456
        jne     .cr5pre_restore_fail
        cmp     ebp, 0x88881234
        jne     .cr5pre_restore_fail
        ; IVT 15h MUST STILL point to our int15_clobber (not hooked by AH=00h!)
        cmp     word [0x15*4], int15_clobber
        jne     .cr5pre_restore_fail
        cmp     word [0x15*4+2], 0
        jne     .cr5pre_restore_fail
        ; Restore original BIOS INT 15h before live 88h check
        cli
        mov     ax, [orig_15]
        mov     [0x15*4], ax
        mov     ax, [orig_15+2]
        mov     [0x15*4+2], ax
        sti
        mov     ah, 0x88
        clc
        int     15h
        jc      .cr5pre_fail
        test    ax, ax
        jz      .cr5pre_fail
        mov     si, msg_cr5pre_ok
        call    ser_puts
        jmp     .t5
.cr5pre_restore_fail:
        cli
        mov     ax, [orig_15]
        mov     [0x15*4], ax
        mov     ax, [orig_15+2]
        mov     [0x15*4+2], ax
        sti
.cr5pre_fail:
        mov     si, msg_cr5pre_fail
        call    ser_puts
        inc     word [fail_cnt]

.t5:
        ; --- TEST 5: CR5 (on 1st alloc!) + CR1 + H5 (cold first-Move w/ 32/32 handles) ---
        ; 1st non-Version call (AH=09h) MUST immediately hook IVT 15h -> 2000h (MR7!)
        mov     ah, 0x09
        mov     dx, 1
        call    far [xms_fp]
        cmp     ax, 1
        jne     .cr1_fail
        mov     [handles+0], dx

        ; Verify IVT 15h hooked to 2000h AND reclaimed 0xCC tail was NOT touched
        ; by lazy initialization's BSS-zero (MR7)!
        cmp     word [0x15*4+2], 0x2000
        jne     .cr5post_fail
        mov     ah, 0x88
        stc
        int     15h
        jc      .cr5post_fail
        test    ax, ax
        jnz     .cr5post_fail
        push    es
        mov     ax, 0x2000
        mov     es, ax
        mov     di, [rh_end_off]
        xor     cx, cx
        sub     cx, di
        mov     al, 0xCC
        cld
        repe    scasb
        pop     es
        jne     .cr5post_fail           ; FAIL if lazy init wrote past rh_end_off!
        mov     si, msg_cr5post_ok
        call    ser_puts

        ; Allocate remaining 31 handles (32/32 occupied)
        mov     cx, 1
.alloc_rest:
        push    cx
        mov     ah, 0x09
        mov     dx, 1
        call    far [xms_fp]
        pop     cx
        cmp     ax, 1
        jne     .cr1_fail
        mov     bx, cx
        shl     bx, 1
        mov     [handles+bx], dx
        inc     cx
        cmp     cx, 32
        jb      .alloc_rest

        ; Confirm 33rd alloc fails with BL=A1h
        mov     ah, 0x09
        mov     dx, 1
        call    far [xms_fp]
        test    ax, ax
        jnz     .cr1_fail
        cmp     bl, 0xA1
        jne     .cr1_fail

        ; Cold first-Move EVER with all 32 handles occupied:
        ;   (a) Invalid OOB Move to H1:1024 len 16 -> MUST return AX=0, BL=A6h
        ;       AND must NOT overwrite adjacent H2[0..15] with self-test pat!
        mov     dword [mv_len], 16
        mov     word  [mv_sh], 0
        mov     word  [mv_so], conv_src
        mov     word  [mv_so+2], 0
        mov     ax, [handles+0]
        mov     word  [mv_dh], ax
        mov     dword [mv_do], 1024
        mov     si, mv_len
        mov     ah, 0x0B
        call    far [xms_fp]
        test    ax, ax
        jnz     .cr1_fail
        cmp     bl, 0xA6
        jne     .cr1_fail

        ; Pre-fill conv_dst[0..15] with 0xAA so a no-op read cannot falsely pass (MR7)!
        mov     cx, 16
        xor     bx, bx
.prefill_h2:
        mov     byte [conv_dst+bx], 0xAA
        inc     bx
        loop    .prefill_h2

        ; Read adjacent H2[0..15] -> conv_dst (with ES=0 explicitly, MR7!) and
        ; verify BOTH: (1) != selftest_pat AND (2) == untouched zeroed RAM!
        mov     dword [mv_len], 16
        mov     ax, [handles+2]         ; H2 (adjacent handle)
        mov     word  [mv_sh], ax
        mov     dword [mv_so], 0
        mov     word  [mv_dh], 0
        mov     word  [mv_do], conv_dst
        mov     word  [mv_do+2], 0
        mov     si, mv_len
        mov     ah, 0x0B
        call    far [xms_fp]
        cmp     ax, 1
        jne     .cr1_fail
        xor     ax, ax
        mov     es, ax                  ; CRITICAL (MR7): INT 2Fh/4310h left ES=2000h!
        mov     si, conv_dst
        mov     di, selftest_pat
        mov     cx, 16
        cld
        repe    cmpsb
        je      .cr1_fail               ; FAIL if H2[0..15] == self-test pattern!
        mov     cx, 16
        xor     bx, bx
.vfy_h2_zero:
        cmp     byte [conv_dst+bx], 0   ; fresh QEMU extended RAM is zero -> untouched!
        jne     .cr1_fail
        inc     bx
        loop    .vfy_h2_zero

        ;   (b) Fill conv_src[0..63] = 0x30+i, Move conv_src -> H1:0 (len 64)
        mov     cx, 64
        xor     bx, bx
.fill1:
        mov     al, bl
        add     al, 0x30
        mov     [conv_src+bx], al
        mov     byte [conv_dst+bx], 0
        inc     bx
        loop    .fill1

        mov     dword [mv_len], 64
        mov     word  [mv_sh], 0
        mov     word  [mv_so], conv_src
        mov     word  [mv_so+2], 0
        mov     ax, [handles+0]
        mov     word  [mv_dh], ax
        mov     dword [mv_do], 0
        mov     si, mv_len
        mov     ah, 0x0B
        call    far [xms_fp]
        cmp     ax, 1
        jne     .cr1_fail

        ;   (c) Overlapping Move H1:0 -> H1:16 len 32 with ALL 32 handles occupied!
        mov     dword [mv_len], 32
        mov     ax, [handles+0]
        mov     word  [mv_sh], ax
        mov     dword [mv_so], 0
        mov     word  [mv_dh], ax
        mov     dword [mv_do], 16
        mov     si, mv_len
        mov     ah, 0x0B
        call    far [xms_fp]
        cmp     ax, 1
        jne     .cr1_fail

        ; Read back H1:16..47 -> conv_dst[0..31] and verify == 0x30..0x4F!
        mov     dword [mv_len], 32
        mov     ax, [handles+0]
        mov     word  [mv_sh], ax
        mov     dword [mv_so], 16
        mov     word  [mv_dh], 0
        mov     word  [mv_do], conv_dst
        mov     word  [mv_do+2], 0
        mov     si, mv_len
        mov     ah, 0x0B
        call    far [xms_fp]
        cmp     ax, 1
        jne     .cr1_fail

        mov     cx, 32
        xor     bx, bx
.vfy_ovl:
        mov     al, bl
        add     al, 0x30
        cmp     [conv_dst+bx], al
        jne     .cr1_fail
        inc     bx
        loop    .vfy_ovl

        ; Free all 32 handles cleanly
        xor     cx, cx
.free_all:
        push    cx
        mov     bx, cx
        shl     bx, 1
        mov     dx, [handles+bx]
        mov     ah, 0x0A
        call    far [xms_fp]
        pop     cx
        cmp     ax, 1
        jne     .cr1_fail
        inc     cx
        cmp     cx, 32
        jb      .free_all

        mov     si, msg_cr1_ok
        call    ser_puts
        jmp     .t6

.cr5post_fail:
        mov     si, msg_cr5post_fail
        call    ser_puts
        inc     word [fail_cnt]
        jmp     .t6
.cr1_fail:
        mov     si, msg_cr1_fail
        call    ser_puts
        inc     word [fail_cnt]

.t6:
        ; --- TEST 6: C1 32-bit super-fn AH=88h (.d32, SS!=CS, DI & BP preserved) ---
        mov     di, 0xBEEF
        mov     bp, 0x5678
        mov     ah, 0x88
        call    far [xms_fp]
        test    eax, eax
        jz      .d32_fail
        cmp     ecx, 0x00100000
        jbe     .d32_fail
        cmp     di, 0xBEEF
        jne     .d32_fail
        cmp     bp, 0x5678
        jne     .d32_fail
        mov     si, msg_d32_ok
        call    ser_puts
        jmp     .t7
.d32_fail:
        mov     si, msg_d32_fail
        call    ser_puts
        inc     word [fail_cnt]

.t7:
        ; --- TEST 7: C1 IF=0 preserved across real metadata call (AH=08h!) ---
        cli
        mov     ah, 0x08
        call    far [xms_fp]
        pushf
        pop     bx
        sti
        test    bh, 0x02
        jnz     .if0_fail
        test    ax, ax
        jz      .if0_fail
        mov     si, msg_if0_ok
        call    ser_puts
        jmp     .t8
.if0_fail:
        mov     si, msg_if0_fail
        call    ser_puts
        inc     word [fail_cnt]

.t8:
        ; --- TEST 8: 8 KB (2x4K) unreal Move data integrity + GDTR base & limit + canaries ---
        mov     ah, 0x09
        mov     dx, 64
        call    far [xms_fp]
        cmp     ax, 1
        jne     .mv_fail
        mov     [h_emb], dx

        mov     ah, 0x0C
        mov     dx, [h_emb]
        call    far [xms_fp]
        cmp     ax, 1
        jne     .mv_fail
        cmp     dx, 0x0011              ; linear >= 0x00110000 (above HMA)
        jb      .mv_fail

        ; Fill 8,192 B at 4000:0000 with non-repeating pattern; zero 4200:0000
        push    es
        mov     ax, 0x4000
        mov     es, ax
        xor     bx, bx
        mov     cx, 8192
.fill8k:
        mov     al, bl
        xor     al, bh
        xor     al, 0xA5
        mov     [es:bx], al
        inc     bx
        loop    .fill8k
        mov     ax, 0x4200
        mov     es, ax
        xor     di, di
        xor     ax, ax
        mov     cx, 4096
        cld
        rep     stosw
        pop     es

        ; Load 32-bit GDTR base=0x01234560, limit=0x0017 across 8 KB unreal Move
        o32 sgdt [saved_gdtr]
        o32 lgdt [test_gdtr]

        mov     dword [mv_len], 8192
        mov     word  [mv_sh], 0
        mov     word  [mv_so], 0x0000
        mov     word  [mv_so+2], 0x4000
        mov     ax, [h_emb]
        mov     word  [mv_dh], ax
        mov     dword [mv_do], 0
        mov     si, mv_len
        mov     ah, 0x0B
        call    far [xms_fp]
        cmp     ax, 1
        jne     .mv_fail_gdt

        o32 sgdt [check_gdtr]
        o32 lgdt [saved_gdtr]
        cmp     word  [check_gdtr+0], 0x002F       ; distinct GDTR limit != private 0x0017 (MR7!)
        jne     .gdt_fail
        cmp     dword [check_gdtr+2], 0x01234560   ; 32-bit GDTR base preserved!
        jne     .gdt_fail

        ; Read back all 8,192 B from H:0 -> 4200:0000 and verify byte-for-byte!
        mov     dword [mv_len], 8192
        mov     ax, [h_emb]
        mov     word  [mv_sh], ax
        mov     dword [mv_so], 0
        mov     word  [mv_dh], 0
        mov     word  [mv_do], 0x0000
        mov     word  [mv_do+2], 0x4200
        mov     si, mv_len
        mov     ah, 0x0B
        call    far [xms_fp]
        cmp     ax, 1
        jne     .mv_fail

        push    ds
        push    es
        mov     ax, 0x4000
        mov     ds, ax
        mov     ax, 0x4200
        mov     es, ax
        xor     si, si
        xor     di, di
        mov     cx, 4096
        cld
        repe    cmpsw
        pop     es
        pop     ds
        jne     .mv_fail

        mov     si, msg_h9_ok
        call    ser_puts

        ; Unlock + Free with BP/SI/DI callee-saved canaries verified after each!
        mov     bp, 0x5678
        mov     si, 0x6789
        mov     di, 0x789A
        mov     ah, 0x0D
        mov     dx, [h_emb]
        call    far [xms_fp]
        cmp     ax, 1
        jne     .mv_fail
        cmp     bp, 0x5678
        jne     .mv_fail
        cmp     si, 0x6789
        jne     .mv_fail
        cmp     di, 0x789A
        jne     .mv_fail

        mov     ah, 0x0A
        mov     dx, [h_emb]
        call    far [xms_fp]
        cmp     ax, 1
        jne     .mv_fail
        cmp     bp, 0x5678
        jne     .mv_fail
        cmp     si, 0x6789
        jne     .mv_fail
        cmp     di, 0x789A
        jne     .mv_fail

        mov     si, msg_xms_ok
        call    ser_puts
        jmp     .done

.mv_fail_gdt:
        o32 lgdt [saved_gdtr]
.mv_fail:
        mov     si, msg_xms_fail
        call    ser_puts
        inc     word [fail_cnt]
        jmp     .done
.gdt_fail:
        mov     si, msg_h9_fail
        call    ser_puts
        inc     word [fail_cnt]

.done:
        cmp     word [fail_cnt], 0
        jne     .exit_fail
        mov     si, msg_all_pass
        call    ser_puts
        mov     dx, 0x00F4
        mov     al, 0                   ; QEMU exits with 1
        out     dx, al
        cli
        hlt
.exit_fail:
        mov     si, msg_any_fail
        call    ser_puts
        mov     dx, 0x00F4
        mov     al, 1                   ; QEMU exits with 3
        out     dx, al
        cli
        hlt

; Firmware-clobbering INT 15h/88h wrapper (CR5): calls real BIOS INT 15h, then
; intentionally corrupts ALL 7 32-bit GP upper halves + non-AX low words!
int15_clobber:
        cmp     ah, 0x88
        jne     .i15_chain
        pushf
        call    far [cs:orig_15]
        push    ax
        mov     eax, 0xDEAD0000
        pop     ax                      ; preserve real BIOS AX, clobber EAX[31:16]
        mov     ebx, 0xDEAD1111
        mov     ecx, 0xDEAD2222
        mov     edx, 0xDEAD3333
        mov     esi, 0xDEAD4444
        mov     edi, 0xDEAD5555
        mov     ebp, 0xDEAD6666
        clc
        retf    2
.i15_chain:
        jmp     far [cs:orig_15]

; Bare /CLAIM=D00-E000 test (no /CLAIM=0-0): must NOT touch 0D00:0000!
test_bad_claim_bare:
        push    si
        call    restore_bios_ivt
        push    ds
        push    es
        mov     ax, 0x2000
        mov     ds, ax
        mov     ax, 0x3000
        mov     es, ax
        xor     si, si
        xor     di, di
        mov     cx, 0x8000
        cld
        rep     movsw
        pop     es
        pop     ds
        push    es
        mov     ax, 0x0D00
        mov     es, ax
        mov     word [es:0], 0xCAFE
        pop     es
        pop     si
        mov     [rh_cmd_off], si
        mov     word [rh_cmd_seg], 0
        mov     word [rh_end_off], 0
        mov     word [rh_end_seg], 0
        mov     ax, 0x3000
        call    call_driver_init
        call    restore_bios_ivt
        push    es
        mov     ax, 0x0D00
        mov     es, ax
        mov     ax, [es:0]
        pop     es
        cmp     ax, 0xCAFE
        jne     .tbcb_fail
        clc
        ret
.tbcb_fail:
        stc
        ret

; Test one malformed /CLAIM= string following valid /CLAIM=B800-C000 (32 KB
; writable VGA RAM in headless QEMU): if the malformed /CLAIM= is REJECTED,
; B800-C000 stays active and driver loads HIGH (rh_end_off < 1000h) with
; 0D00:0000 untouched; if ACCEPTED, driver falls back low or corrupts 0D00 (MR7)!
test_bad_claim_high:
        push    si
        call    restore_bios_ivt
        push    ds
        push    es
        mov     ax, 0x2000
        mov     ds, ax
        mov     ax, 0x3000
        mov     es, ax
        xor     si, si
        xor     di, di
        mov     cx, 0x8000
        cld
        rep     movsw
        pop     es
        pop     ds
        push    es
        mov     ax, 0x0D00
        mov     es, ax
        mov     word [es:0], 0xCAFE
        pop     es
        pop     si
        mov     [rh_cmd_off], si
        mov     word [rh_cmd_seg], 0
        mov     word [rh_end_off], 0
        mov     word [rh_end_seg], 0
        mov     ax, 0x3000
        call    call_driver_init
        call    restore_bios_ivt
        ; Verify 0D00:0000 untouched AND driver loaded HIGH (rh_end_off < 1000h)!
        push    es
        mov     ax, 0x0D00
        mov     es, ax
        mov     ax, [es:0]
        pop     es
        cmp     ax, 0xCAFE
        jne     .tbch_fail
        cmp     word [rh_end_seg], 0x3000
        jne     .tbch_fail
        cmp     word [rh_end_off], 0x1000
        jae     .tbch_fail
        clc
        ret
.tbch_fail:
        stc
        ret

restore_bios_ivt:
        push    ax
        cli
        mov     ax, [orig_15]
        mov     [0x15*4], ax
        mov     ax, [orig_15+2]
        mov     [0x15*4+2], ax
        mov     ax, [orig_2f]
        mov     [0x2F*4], ax
        mov     ax, [orig_2f+2]
        mov     [0x2F*4+2], ax
        sti
        pop     ax
        ret

int3_trap:
        xor     ax, ax
        mov     ds, ax
        mov     si, msg_int3_fail
        call    ser_puts
        mov     dx, 0x00F4
        mov     al, 2
        out     dx, al
        cli
        hlt

call_driver_init:
        push    es
        mov     es, ax
        mov     bx, [es:6]
        mov     [drv_fp], bx
        mov     [drv_fp+2], ax
        mov     bx, [es:8]
        mov     [drv_int_fp], bx
        mov     [drv_int_fp+2], ax
        xor     bx, bx
        mov     es, bx
        mov     bx, rh_buf
        call    far [drv_fp]
        call    far [drv_int_fp]
        pop     es
        ret

int21_shim:
        cmp     ah, 0x35
        je      .gvec
        cmp     ah, 0x25
        je      .svec
        iret
.gvec:
        push    si
        push    ds
        xor     bx, bx
        mov     ds, bx
        mov     bl, al
        shl     bx, 2
        mov     si, bx
        mov     bx, [si]
        mov     es, [si+2]
        pop     ds
        pop     si
        iret
.svec:
        push    bx
        push    es
        xor     bx, bx
        mov     es, bx
        mov     bl, al
        shl     bx, 2
        cli
        mov     [es:bx], dx
        mov     [es:bx+2], ds
        sti
        pop     es
        pop     bx
        iret

ser_puts:
        push    ax
        push    dx
.sp_lp:
        lodsb
        test    al, al
        jz      .sp_done
        mov     dx, 0x00E9
        out     dx, al
        jmp     .sp_lp
.sp_done:
        pop     dx
        pop     ax
        ret

;--- Data ---
orig_15     dd 0
orig_2f     dd 0
drv_fp      dd 0
drv_int_fp  dd 0
xms_fp      dd 0
h_emb       dw 0
fail_cnt    dw 0
handles     times 32 dw 0

test_gdtr   dw 0x002F
            dd 0x01234560
saved_gdtr  times 6 db 0
check_gdtr  times 6 db 0

selftest_pat db 0x55,0xAA,0x01,0xFE,0x10,0xEF,0x7C,0x83,0x00,0xFF,0x5A,0xA5,0x3C,0xC3,0x69,0x96

rh_buf:
        db      22
        db      0
        db      0
        dw      0
        times 8 db 0
        db      0
rh_end_off dw   0
rh_end_seg dw   0
rh_cmd_off dw   0
rh_cmd_seg dw   0

cmd_low      db "XMMX86.SYS /CLAIM=0-0", 13, 10, 0
cmd_bad_bare db "XMMX86.SYS /CLAIM=D00-E000", 13, 10, 0
cmd_bad_1    db "XMMX86.SYS /CLAIM=B800-C000 /CLAIM=D00-E000", 13, 10, 0
cmd_bad_2    db "XMMX86.SYS /CLAIM=B800-C000 /CLAIM=D000-E0000", 13, 10, 0
cmd_bad_3    db "XMMX86.SYS /CLAIM=B800-C000 /CLAIM=D000-D000", 13, 10, 0

mv_len  dd 0
mv_sh   dw 0
mv_so   dd 0
mv_dh   dw 0
mv_do   dd 0

conv_src times 64 db 0
conv_dst times 64 db 0

msg_banner      db "=== XMMX86 Hardened Real-Mode QEMU Test (SS=5000 != CS=2000) ===", 13, 10, 0
msg_c6_ok       db "  PASS  C6+MR2: All 3 malformed /CLAIM= variants rejected (distinguishable high vs low)", 13, 10, 0
msg_c6_fail     db "  FAIL  C6+MR2: Malformed /CLAIM= corrupted RAM or overrode B800-C000!", 13, 10, 0
msg_c2_ok       db "  PASS  C2: Exact low-load resident-end verified + reclaimed tail poisoned 0xCC", 13, 10, 0
msg_c2_fail     db "  FAIL  C2: Low-load resident-end truncated!", 13, 10, 0
msg_abi_ok      db "  PASS  ABI: INT 2Fh 4300/4310 -> ES=2000h + EB 03 90 90 90 header", 13, 10, 0
msg_abi_fail    db "  FAIL  ABI: INT 2Fh segment or hook header mismatch!", 13, 10, 0
msg_cr5pre_ok   db "  PASS  CR5+C1: IVT 15h unhooked after INIT & AH=00h (all 32-bit EAX..EBP upper halves kept)", 13, 10, 0
msg_cr5pre_fail db "  FAIL  CR5+C1: IVT 15h hooked early or AH=00h canary mismatch!", 13, 10, 0
msg_cr5post_ok  db "  PASS  CR5: IVT 15h hooked to 2000h & AH=88h->0 on 1st non-Version call", 13, 10, 0
msg_cr5post_fail db "  FAIL  CR5: IVT 15h hook or AH=88h->0 failed on 1st non-Version call!", 13, 10, 0
msg_cr1_ok      db "  PASS  CR1+H5: Cold first-Move w/ 32/32 handles (OOB=A6h, H2 clean, overlap exact)", 13, 10, 0
msg_cr1_fail    db "  FAIL  CR1+H5: Cold first-Move with 32 handles failed!", 13, 10, 0
msg_d32_ok      db "  PASS  C1: XMS 88h (.d32, SS!=CS, DI & BP preserved)", 13, 10, 0
msg_d32_fail    db "  FAIL  C1: XMS 88h (.d32) failed!", 13, 10, 0
msg_if0_ok      db "  PASS  C1: XMS AH=08h preserves IF=0", 13, 10, 0
msg_if0_fail    db "  FAIL  C1: XMS AH=08h clobbered IF=0!", 13, 10, 0
msg_h9_ok       db "  PASS  H9+HR4: 8 KB (2x4K) unreal Move byte-exact + GDTR base & limit intact", 13, 10, 0
msg_h9_fail     db "  FAIL  H9+HR4: Unreal Move corrupted GDTR base/limit!", 13, 10, 0
msg_xms_ok      db "  PASS  XMS: Lock(>HMA)/Unlock/Free preserve BP/SI/DI canaries", 13, 10, 0
msg_xms_fail    db "  FAIL  XMS: Lock/Unlock/Free, 8 KB verify, or canary check failed!", 13, 10, 0
msg_int3_fail   db "  FAIL  C2: Executed 0xCC-poisoned reclaimed _ITEXT!", 13, 10, 0
msg_all_pass    db "RESULT: ALL REAL-MODE CHECKS PASSED", 13, 10, 0
msg_any_fail    db "RESULT: REAL-MODE CHECKS FAILED", 13, 10, 0

        times (4608 - ($ - $$)) db 0    ; pad stage1 (512) + stage2 (4096) = 4608 B (9 sectors)
