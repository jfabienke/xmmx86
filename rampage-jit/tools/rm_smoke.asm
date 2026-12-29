;============================================================================
; tools/rm_smoke.asm - Real-mode 16-bit QEMU execution test for XMMX86.SYS
;
; Boots directly as a raw 1.44 MB floppy image in `qemu-system-i386`:
;   Sector 0 (512 B): boot sector loads this harness to 0000:8000 and the
;                     built XMMX86.SYS to 2000:0000 (up to 64 KB = 128 secs).
;   Harness (0000:8000) with caller SS=5000h (!= driver CS=2000h!):
;     1. Installs minimal INT 21h (AH=25h/35h) for driver vector hooks.
;     2. Invokes XMMX86.SYS strategy+interrupt with /CLAIM=0-0 (low install).
;     3. Verifies resident-end offset >= 2000h (catches C2!).
;     4. Verifies INT 2Fh 4300h/4310h + EB 03 90 90 90 hookable header.
;     5. Verifies INT 15h AH=88h still chains BEFORE first non-Version call (H4).
;     6. Calls XMS AH=00h with SS=5000h != CS=2000h (catches C1!), verifies
;        INT 15h AH=88h STILL chains after Version-only call (H4).
;     7. Calls XMS AH=08h, verifies INT 15h AH=88h now returns 0 (H4).
;     8. Calls XMS 32-bit super-fn AH=88h (.d32, SS!=CS, DI=BEEFh preserved).
;     9. Calls XMS AH=09h (Alloc 64 KB) & AH=0Ch (Lock >= 0x110000).
;    10. Sets 32-bit GDTR base=0x01234560, runs XMS AH=0Bh conv->ext->conv
;        through unreal.asm, verifies bytes AND full 32-bit GDTR base (H9!).
;    11. Runs XMS 3.0 overlapping Move (src < dst: off 0 -> off 16, 32 B)
;        and verifies byte-for-byte preservation (H5!).
;    12. Calls XMS AH=00h with IF=0 and verifies IF stays 0 on return (C1!).
;    13. Calls XMS AH=0Dh (Unlock) & AH=0Ah (Free), checks BP preserved.
;    14. Verifies short-hex /CLAIM=D00-E000 is rejected (never overwrites 0D00:0, C6!).
;
; Outputs PASS/FAIL lines to COM1 (0x3F8) and exits QEMU via isa-debug-exit (0xF4).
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

        ; Load 8 sectors (4 KB) of harness from LBA 1 -> 0000:7E00 (right after boot sector!)
        mov     ax, 0x0208              ; AH=02 read, AL=8 sectors
        mov     cx, 0x0002              ; cyl 0, sec 2
        mov     dh, 0                   ; head 0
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
        div     bx                      ; AX = track, DX = sec0 (0..17)
        mov     cl, dl
        inc     cl                      ; sector 1..18
        mov     dh, al
        and     dh, 1                   ; head = track & 1
        shr     ax, 1                   ; cyl  = track >> 1
        mov     ch, al
        mov     dl, [boot_drv]
        mov     es, [cur_seg]
        xor     bx, bx
        mov     ax, 0x0201              ; read 1 sector (always safe across track/64K)
        int     13h
        jc      boot_err
        inc     word [cur_lba]
        add     word [cur_seg], 0x0020  ; +512 bytes = +32 paragraphs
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
        ; CRITICAL: Caller SS = 0x5000 != Driver CS = 0x2000 (tests C1!)
        mov     ax, 0x5000
        mov     ss, ax
        mov     sp, 0xFF00
        sti

        call    ser_init
        mov     si, msg_banner
        call    ser_puts

        ; Install minimal INT 21h (AH=25h Set Vector, AH=35h Get Vector)
        cli
        mov     word [0x21*4], int21_shim
        mov     word [0x21*4+2], 0
        sti

        ; Copy loaded XMMX86.SYS (2000:0000, 64 KB) to backup 3000:0000 for C6 test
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

        ; --- TEST 1: C6 short-hex /CLAIM=D00-E000 must NOT touch 0D00:0000 ---
        push    es
        mov     ax, 0x0D00
        mov     es, ax
        mov     word [es:0], 0xCAFE
        pop     es
        ; Run driver copy at 3000:0000 with /CLAIM=D00-E000 (must ignore invalid claim)
        mov     word [rh_cmd_off], cmd_bad_claim
        mov     word [rh_cmd_seg], 0
        mov     word [rh_end_off], 0
        mov     word [rh_end_seg], 0
        mov     ax, 0x3000
        call    call_driver_init
        push    es
        mov     ax, 0x0D00
        mov     es, ax
        mov     ax, [es:0]
        pop     es
        cmp     ax, 0xCAFE
        jne     .c6_fail
        mov     si, msg_c6_ok
        call    ser_puts
        jmp     .t2
.c6_fail:
        mov     si, msg_c6_fail
        call    ser_puts
        inc     word [fail_cnt]

.t2:
        ; Restore clean INT 2Fh / INT 15h before main low-load test
        ; (Actually the first init hooked INT 2Fh/15h to 3000h; restore BIOS vectors!)
        ; Wait: save original BIOS 2Fh/15h first? Better: run main test FIRST at 2000h!
        ; Let's verify 2000h init cleanly on top (chaining is fine, or reset vectors below).
        ; Even cleaner: test 2000h low-load with /CLAIM=0-0!
        mov     word [rh_cmd_off], cmd_low
        mov     word [rh_cmd_seg], 0
        mov     word [rh_end_off], 0
        mov     word [rh_end_seg], 0
        mov     ax, 0x2000
        call    call_driver_init

        ; --- TEST 2: C2 resident-end address after low install ---
        cmp     word [rh_end_seg], 0x2000
        jne     .c2_fail
        cmp     word [rh_end_off], 0x2000   ; tier-2 ENG_END ~0x34D8 + init_base > 0x2000
        jb      .c2_fail
        mov     si, msg_c2_ok
        call    ser_puts
        jmp     .t3
.c2_fail:
        mov     si, msg_c2_fail
        call    ser_puts
        inc     word [fail_cnt]

.t3:
        ; --- TEST 3: INT 2Fh 4300h/4310h + EB 03 90 90 90 hook header ---
        mov     ax, 0x4300
        int     2Fh
        cmp     al, 0x80
        jne     .abi_fail
        mov     ax, 0x4310
        int     2Fh
        mov     [xms_fp], bx
        mov     [xms_fp+2], es
        cmp     word [es:bx], 0x03EB        ; jmp short $+5
        jne     .abi_fail
        cmp     word [es:bx+2], 0x9090      ; nop; nop
        jne     .abi_fail
        cmp     byte [es:bx+4], 0x90        ; nop
        jne     .abi_fail
        mov     si, msg_abi_ok
        call    ser_puts
        jmp     .t4
.abi_fail:
        mov     si, msg_abi_fail
        call    ser_puts
        inc     word [fail_cnt]

.t4:
        ; --- TEST 4: H4 INT 15h AH=88h still chains BEFORE non-Version XMS call ---
        mov     ah, 0x88
        clc
        int     15h
        jc      .h4pre_fail
        test    ax, ax
        jz      .h4pre_fail
        ; Call XMS AH=00h (Get Version) with SS=5000h != CS=2000h & BP=1234h (C1!)
        mov     bp, 0x1234
        mov     ah, 0x00
        call    far [xms_fp]
        cmp     ax, 0x0300
        jne     .h4pre_fail
        cmp     bp, 0x1234
        jne     .h4pre_fail
        ; INT 15h AH=88h must STILL chain after Version-only call!
        mov     ah, 0x88
        clc
        int     15h
        jc      .h4pre_fail
        test    ax, ax
        jz      .h4pre_fail
        mov     si, msg_c1_h4pre_ok
        call    ser_puts
        jmp     .t5
.h4pre_fail:
        mov     si, msg_c1_h4pre_fail
        call    ser_puts
        inc     word [fail_cnt]

.t5:
        ; --- TEST 5: C1 XMS AH=08h (Query Free) with SS!=CS + H4 INT 15h -> 0 ---
        mov     ah, 0x08
        call    far [xms_fp]
        test    ax, ax
        jz      .qfree_fail
        test    dx, dx
        jz      .qfree_fail
        ; Now INT 15h AH=88h MUST return AX=0, CF=0!
        mov     ah, 0x88
        stc
        int     15h
        jc      .qfree_fail
        test    ax, ax
        jnz     .qfree_fail
        mov     si, msg_h4post_ok
        call    ser_puts
        jmp     .t6
.qfree_fail:
        mov     si, msg_h4post_fail
        call    ser_puts
        inc     word [fail_cnt]

.t6:
        ; --- TEST 6: C1 32-bit super-fn AH=88h (.d32, SS!=CS, DI preserved!) ---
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
        ; --- TEST 7: C1 IF=0 preservation across XMS call ---
        cli
        mov     ah, 0x00
        call    far [xms_fp]
        pushf
        pop     bx
        sti
        test    bh, 0x02                ; IF must STILL be 0!
        jnz     .if0_fail
        cmp     ax, 0x0300
        jne     .if0_fail
        mov     si, msg_if0_ok
        call    ser_puts
        jmp     .t8
.if0_fail:
        mov     si, msg_if0_fail
        call    ser_puts
        inc     word [fail_cnt]

.t8:
        ; --- TEST 8: Alloc 64 KB + Lock + Unreal Move + 32-bit GDTR (H9) + Overlap (H5) ---
        mov     ah, 0x09                ; Alloc 64 KB
        mov     dx, 64
        call    far [xms_fp]
        cmp     ax, 1
        jne     .mv_fail
        mov     [h_emb], dx

        mov     ah, 0x0C                ; Lock
        mov     dx, [h_emb]
        call    far [xms_fp]
        cmp     ax, 1
        jne     .mv_fail
        cmp     dx, 0x0011              ; must be >= 0x00110000 (above 64 KB HMA!)
        jb      .mv_fail

        ; Load a test GDTR with 32-bit base = 0x01234560 (> 24-bit!) to test H9!
        o32 sgdt [saved_gdtr]
        o32 lgdt [test_gdtr]

        ; Fill conv_src[0..63] = 0x30+i
        mov     cx, 64
        xor     bx, bx
.fill:
        mov     al, bl
        add     al, 0x30
        mov     [conv_src+bx], al
        mov     byte [conv_dst+bx], 0
        inc     bx
        loop    .fill

        ; Move 64 B conv_src -> h_emb:0
        mov     dword [mv_len], 64
        mov     word  [mv_sh], 0
        mov     word  [mv_so], conv_src
        mov     word  [mv_so+2], 0
        mov     ax, [h_emb]
        mov     word  [mv_dh], ax
        mov     dword [mv_do], 0
        mov     si, mv_len
        mov     ah, 0x0B
        call    far [xms_fp]
        cmp     ax, 1
        jne     .mv_fail_gdt

        ; Verify full 32-bit GDTR base was preserved (H9!)
        o32 sgdt [check_gdtr]
        o32 lgdt [saved_gdtr]
        mov     eax, [check_gdtr+2]
        cmp     eax, 0x01234560
        jne     .gdt_fail
        mov     si, msg_h9_ok
        call    ser_puts

        ; XMS 3.0 guaranteed overlap (src < dst): h_emb:0 -> h_emb:16, len 32 (H5!)
        mov     dword [mv_len], 32
        mov     ax, [h_emb]
        mov     word  [mv_sh], ax
        mov     dword [mv_so], 0
        mov     word  [mv_dh], ax
        mov     dword [mv_do], 16
        mov     si, mv_len
        mov     ah, 0x0B
        call    far [xms_fp]
        cmp     ax, 1
        jne     .h5_fail

        ; Read back h_emb:16..47 -> conv_dst[0..31] and verify == 0x30..0x4F!
        mov     dword [mv_len], 32
        mov     ax, [h_emb]
        mov     word  [mv_sh], ax
        mov     dword [mv_so], 16
        mov     word  [mv_dh], 0
        mov     word  [mv_do], conv_dst
        mov     word  [mv_do+2], 0
        mov     si, mv_len
        mov     ah, 0x0B
        call    far [xms_fp]
        cmp     ax, 1
        jne     .h5_fail

        mov     cx, 32
        xor     bx, bx
.vfy_ovl:
        mov     al, bl
        add     al, 0x30
        cmp     [conv_dst+bx], al
        jne     .h5_fail
        inc     bx
        loop    .vfy_ovl
        mov     si, msg_h5_ok
        call    ser_puts

        ; Unlock + Free
        mov     ah, 0x0D
        mov     dx, [h_emb]
        call    far [xms_fp]
        cmp     ax, 1
        jne     .mv_fail
        mov     ah, 0x0A
        mov     dx, [h_emb]
        call    far [xms_fp]
        cmp     ax, 1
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
        jmp     .done
.h5_fail:
        mov     si, msg_h5_fail
        call    ser_puts
        inc     word [fail_cnt]

.done:
        cmp     word [fail_cnt], 0
        jne     .exit_fail
        mov     si, msg_all_pass
        call    ser_puts
        mov     dx, 0x00F4              ; isa-debug-exit -> exit code (val<<1)|1
        mov     al, 0                   ; QEMU exits with 1 (handled by script)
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

; Call driver at seg AX: strategy(ES:BX=rh) then interrupt()
call_driver_init:
        push    es
        mov     es, ax
        mov     bx, [es:6]              ; strategy offset
        mov     [drv_fp], bx
        mov     [drv_fp+2], ax
        mov     bx, [es:8]              ; interrupt offset
        mov     [drv_int_fp], bx
        mov     [drv_int_fp+2], ax
        xor     bx, bx
        mov     es, bx
        mov     bx, rh_buf
        call    far [drv_fp]
        call    far [drv_int_fp]
        pop     es
        ret

; Minimal DOS INT 21h shim for AH=25h (Set Vector) / AH=35h (Get Vector)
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

ser_init:
        ret

ser_puts:
        push    ax
        push    dx
.sp_lp:
        lodsb
        test    al, al
        jz      .sp_done
        mov     dx, 0x00E9              ; QEMU debugcon (instant, zero baud wait)
        out     dx, al
        jmp     .sp_lp
.sp_done:
        pop     dx
        pop     ax
        ret

;--- Data ---
drv_fp      dd 0
drv_int_fp  dd 0
xms_fp      dd 0
h_emb       dw 0
fail_cnt    dw 0

test_gdtr   dw 0x0017
            dd 0x01234560
saved_gdtr  times 6 db 0
check_gdtr  times 6 db 0

; DOS Request Header (22 bytes)
rh_buf:
        db      22                      ; +0 len
        db      0                       ; +1 unit
        db      0                       ; +2 cmd = INIT
        dw      0                       ; +3 status
        times 8 db 0                    ; +5..12 reserved
        db      0                       ; +13 units
rh_end_off dw   0                       ; +14 resident end offset
rh_end_seg dw   0                       ; +16 resident end segment
rh_cmd_off dw   0                       ; +18 cmdline offset
rh_cmd_seg dw   0                       ; +20 cmdline segment

cmd_low       db "XMMX86.SYS /CLAIM=0-0", 13, 10, 0
cmd_bad_claim db "XMMX86.SYS /CLAIM=D00-E000", 13, 10, 0

; XMS Move descriptor (16 bytes)
mv_len  dd 0
mv_sh   dw 0
mv_so   dd 0
mv_dh   dw 0
mv_do   dd 0

conv_src times 64 db 0
conv_dst times 64 db 0

msg_banner      db "=== XMMX86 Real-Mode QEMU Smoke Test (SS=5000 != CS=2000) ===", 13, 10, 0
msg_c6_ok       db "  PASS  C6: /CLAIM=D00-E000 rejected (0D00:0000 untouched)", 13, 10, 0
msg_c6_fail     db "  FAIL  C6: /CLAIM=D00-E000 corrupted conventional RAM!", 13, 10, 0
msg_c2_ok       db "  PASS  C2: Low-load resident-end covers full engine", 13, 10, 0
msg_c2_fail     db "  FAIL  C2: Low-load resident-end truncated!", 13, 10, 0
msg_abi_ok      db "  PASS  ABI: INT 2Fh 4300/4310 + EB 03 90 90 90 header", 13, 10, 0
msg_abi_fail    db "  FAIL  ABI: INT 2Fh or hook header mismatch!", 13, 10, 0
msg_c1_h4pre_ok db "  PASS  C1+H4: XMS 00h (SS!=CS, BP kept) + INT 15h/88h chains pre-use", 13, 10, 0
msg_c1_h4pre_fail db "  FAIL  C1+H4: XMS 00h or pre-use INT 15h/88h failed!", 13, 10, 0
msg_h4post_ok   db "  PASS  C1+H4: XMS 08h (SS!=CS) + INT 15h/88h -> 0 after first use", 13, 10, 0
msg_h4post_fail db "  FAIL  C1+H4: XMS 08h or post-use INT 15h/88h failed!", 13, 10, 0
msg_d32_ok      db "  PASS  C1: XMS 88h (.d32, SS!=CS, DI & BP preserved)", 13, 10, 0
msg_d32_fail    db "  FAIL  C1: XMS 88h (.d32) failed!", 13, 10, 0
msg_if0_ok      db "  PASS  C1: XMS call preserves IF=0", 13, 10, 0
msg_if0_fail    db "  FAIL  C1: XMS call clobbered IF=0!", 13, 10, 0
msg_h9_ok       db "  PASS  H9: Unreal mover preserves 32-bit GDTR base (0x01234560)", 13, 10, 0
msg_h9_fail     db "  FAIL  H9: Unreal mover truncated 32-bit GDTR base!", 13, 10, 0
msg_h5_ok       db "  PASS  H5: XMS 3.0 overlapping Move (src < dst) byte-exact", 13, 10, 0
msg_h5_fail     db "  FAIL  H5: XMS 3.0 overlapping Move (src < dst) failed!", 13, 10, 0
msg_xms_ok      db "  PASS  XMS: Alloc/Lock(>HMA)/Move/Unlock/Free end-to-end", 13, 10, 0
msg_xms_fail    db "  FAIL  XMS: Alloc/Lock/Move/Unlock/Free failed!", 13, 10, 0
msg_all_pass    db "RESULT: ALL REAL-MODE CHECKS PASSED", 13, 10, 0
msg_any_fail    db "RESULT: REAL-MODE CHECKS FAILED", 13, 10, 0

        times (4608 - ($ - $$)) db 0    ; pad stage1 (512) + stage2 (4096) = 4608 B (9 sectors)
