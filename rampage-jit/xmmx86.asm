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
eng_entry dd    0                        ; far ptr to the engine (UMB:0, or low fallback)
%ifdef EMS
cur_tier  db    0                        ; CPU tier (0/1/2); EMS wires only on tier 0
ems_eng   dd    0                        ; far ptr to the engine EMS entry (engine:8)
ENG_EMS_ENTRY equ 8                      ; fixed engine offset of ems_eng_entry (xmmeng.asm)
%endif

strategy:
        mov     [cs:rh_off], bx
        mov     [cs:rh_seg], es
        retf

interrupt:
        ; 8086-safe (a real 8088 has no #UD trap): save/restore GP regs explicitly. #69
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
        retf

;----------------------------------------------------------------------------
; INT 2Fh handler (resident). 4300h -> AL=80h; 4310h -> ES:BX = entry tramp.
;----------------------------------------------------------------------------
int2f_handler:
        cmp     ax, 4300h
        je      .installed
        cmp     ax, 4310h
        je      .getentry
        jmp     far [cs:old_2f]
.installed:
        mov     al, 80h
        iret
.getentry:
        push    cs
        pop     es
        mov     bx, xms_entry_tramp
        iret

;----------------------------------------------------------------------------
; xms_entry trampoline (resident). Far-jmp to wherever the engine lives.
;----------------------------------------------------------------------------
xms_entry_tramp:
        jmp     far [cs:eng_entry]

%ifdef EMS
;----------------------------------------------------------------------------
; ems_entry_tramp (resident): the hooked INT 67h vector points here; far-jmp to
; the engine's fixed EMS entry (engine:ENG_EMS_ENTRY -> int67_handler). The
; handler IRETs, so this is a plain jmp (the IRET frame is already on the stack).
;----------------------------------------------------------------------------
ems_entry_tramp:
        jmp     far [cs:ems_eng]

;----------------------------------------------------------------------------
; ems_wire (resident _TEXT): present EMS on tier 0. eng_entry must already point
; at the placed engine. Compute the engine EMS far-entry (base + ENG_EMS_ENTRY)
; and hook INT 67h -> ems_entry_tramp. No device chaining and no map offsets: the
; driver header is already named EMMXXXX0, and the engine EMS entry is at the
; fixed offset 8. (Seeding a board via ems_provider_init is engine-side + pending
; board recognition; until then the manager reports 0 pages -- EMS present, no
; expanded memory.)
;----------------------------------------------------------------------------
ems_wire:
        cmp     byte [cs:cur_tier], 0
        jne     .done
        mov     ax, [cs:eng_entry]      ; engine base offset (0 high / init_base low)
        add     ax, ENG_EMS_ENTRY
        mov     [cs:ems_eng], ax
        mov     ax, [cs:eng_entry+2]    ; engine segment
        mov     [cs:ems_eng+2], ax
        push    es
        xor     cx, cx
        mov     es, cx                  ; IVT segment 0
        cli
        mov     word [es:67h*4], ems_entry_tramp
        mov     [es:67h*4+2], cs
        sti
        pop     es
.done:  ret
%endif

;----------------------------------------------------------------------------
; finalize_low (resident _TEXT): copy the (already-relocated) selected blob down
; to init_base, point eng_entry at it, report resident-end. Runs from _TEXT so
; the copy-down (which overwrites _ITEXT) cannot clobber us. Entry (from do_init,
; DS=CS): SI = source blob offset, CX = byte count, AX = tier ENG_END.
;----------------------------------------------------------------------------
finalize_low:
        push    es
        mov     bx, cs
        mov     es, bx
        mov     di, init_base           ; compact dest (just past the resident stub)
        cld
        rep     movsb                   ; forward, dest < source -> overlap-safe
        pop     es
        mov     word [cs:eng_entry], init_base
        mov     [cs:eng_entry+2], cs
%ifdef EMS
        call    ems_wire                ; tier-0 EMS: hook INT 67h at the placed engine
%endif
        add     ax, init_base           ; resident-end = init_base + tier ENG_END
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
%ifdef LOADHIGH
        call    parse_opts              ; /CLAIM= /EXCLUDE= /ADAPTER* /VERIFY (#72)
%endif
        call    detect_tier             ; AL = 0 (8086) / 1 (286) / 2 (386+)
%ifdef EMS
        mov     [cs:cur_tier], al       ; remember tier; ems_wire gates on tier 0
%endif
        call    select_tier             ; fill sel_* from AL
%ifdef LHTRACE
        push    ax
        mov     al, 074h                ; trace: tier-tailoring active ...
        out     080h, al
        out     0E9h, al
        pop     ax
        out     080h, al                ; ... selected tier number (0/1/2)
        out     0E9h, al
%endif

%ifdef LOADHIGH
        mov     ax, [cs:sel_engpara]
        mov     [cs:eng_para], ax       ; uma_find sizes the run for THIS tier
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

        ; --- eng_entry -> UMB:0 ---
        mov     ax, [cs:umb_seg]
        mov     word [cs:eng_entry], 0
        mov     [cs:eng_entry+2], ax

        ; --- hand the engine the UMB remainder (run - engine slice) (#74) ---
        mov     ax, [cs:umb_run_para]
        sub     ax, [cs:eng_para]       ; paragraphs left after the engine
        jbe     .noumbrem
        mov     es, [cs:umb_seg]
        mov     [es:6], ax              ; boot_umb_para
        mov     ax, [cs:umb_seg]
        add     ax, [cs:eng_para]
        mov     [es:4], ax              ; boot_umb_seg = remainder start
.noumbrem:
%ifdef LHTRACE
        mov     al, 06Ah                ; stage: high-placed, INT 2Fh next
        out     080h, al
        out     0E9h, al
%endif
        call    hook_2f
%ifdef EMS
        call    ems_wire                ; tier-0 EMS: hook INT 67h at the placed (UMB) engine
%endif
        ; --- resident-end = init_base: DOS reclaims _ITEXT (engine now in UMA) ---
        les     bx, [cs:rh_off]
        mov     word [es:bx+14], init_base
        mov     word [es:bx+16], cs
        ret
%endif

;----------------------------------------------------------------------------
; Low path (default, and the no-UMA fallback under -dLOADHIGH): relocate the
; selected blob for the compact dest (init_base), hook INT 2Fh while _ITEXT is
; intact, then jump to finalize_low (_TEXT) to copy it down + go resident.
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
        call    hook_2f                 ; hook while _ITEXT (incl. hook_2f) is intact
        mov     si, [cs:sel_blob]       ; source for the copy-down
        mov     cx, [cs:sel_size]       ; byte count
        mov     ax, [cs:sel_engend]     ; resident-end = init_base + this
        jmp     finalize_low            ; -> resident _TEXT (clobbers _ITEXT)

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
        mov     word [cs:sel_blob],    blob2
        mov     word [cs:sel_size],    blob2_end - blob2
        mov     word [cs:sel_reloc],   reloc2
        mov     word [cs:sel_rcount],  (reloc2_end - reloc2) / 2
        mov     word [cs:sel_engend],  ENG_END2
        mov     word [cs:sel_engpara], (ENG_END2 + 15) / 16
        ret
.s1:    mov     word [cs:sel_blob],    blob1
        mov     word [cs:sel_size],    blob1_end - blob1
        mov     word [cs:sel_reloc],   reloc1
        mov     word [cs:sel_rcount],  (reloc1_end - reloc1) / 2
        mov     word [cs:sel_engend],  ENG_END1
        mov     word [cs:sel_engpara], (ENG_END1 + 15) / 16
        ret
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

;----------------------------------------------------------------------------
; hook_2f: chain + install our INT 2Fh handler
;----------------------------------------------------------------------------
hook_2f:
        mov     ax, 352Fh
        int     21h
        mov     [cs:old_2f], bx
        mov     [cs:old_2f+2], es
        push    ds
        mov     ax, cs
        mov     ds, ax
        mov     dx, int2f_handler
        mov     ax, 252Fh
        int     21h
        pop     ds
        ret

%ifdef LOADHIGH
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
        cmp     word [cs:excl_hi], 0
        je      .noexcl
        cmp     bx, [cs:excl_lo]
        jb      .noexcl
        cmp     bx, [cs:excl_hi]
        jae     .noexcl
        cmp     word [cs:umb_seg], 0
        jne     .lockrun
        mov     bx, [cs:excl_hi]
        mov     dx, bx
        xor     cx, cx
        jmp     .scan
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
        mov     cl, 5
        shl     ax, cl                  ; x 32 paragraphs (512/16)
        jnz     .skiprom
        mov     ax, 0020h
.skiprom:
        cmp     word [cs:umb_seg], 0
        jne     .lockrun
        add     bx, ax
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
        jmp     .scan
.bad:
        mov     [es:0], ah              ; restore (best effort)
        sti
        cmp     word [cs:umb_seg], 0
        jne     .lockrun
        inc     bx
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

umb_seg      dw 0
umb_run_para dw 0               ; full length of the claimed run (engine + UMB remainder, #74)
eng_para     dw 0               ; selected tier's engine paragraphs (set by do_init, #77)
uma_lo       dw UMA_LO          ; scan floor (default; /CLAIM= overrides)
uma_hi       dw UMA_HI          ; scan ceiling (default; /CLAIM= overrides)
excl_lo      dw 0               ; one /EXCLUDE= / /ADAPTER* window; 0,0 = none
excl_hi      dw 0
verify_flag  db 0               ; /VERIFY: extra probe pass

;----------------------------------------------------------------------------
; parse_opts (#72): scan the DEVICE= command line for /CLAIM=lo-hi, /EXCLUDE=lo-
; hi, /ADAPTERRAM=lo-hi, /ADAPTERROM=lo-hi, /VERIFY. Segments are 4 hex digits.
; /ADAPTER* alias /EXCLUDE for the claimer. 8086-safe; init-only.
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
        jmp     .scan
.o_claim:
        call    parse_range
        jnc     .scan
        mov     [cs:uma_lo], cx
        mov     [cs:uma_hi], dx
        jmp     .scan
.o_excl:
        call    parse_range
        jnc     .scan
        mov     [cs:excl_lo], cx
        mov     [cs:excl_hi], dx
        jmp     .scan
.o_verify:
        mov     byte [cs:verify_flag], 1
        jmp     .scan
.done:
%ifdef LHTRACE
        mov     al, 050h
        out     0E9h, al
        mov     al, [cs:uma_lo+1]
        out     0E9h, al
        mov     al, [cs:uma_hi+1]
        out     0E9h, al
        mov     al, [cs:excl_lo+1]
        out     0E9h, al
        mov     al, [cs:excl_hi+1]
        out     0E9h, al
        mov     al, [cs:verify_flag]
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

; parse_range: ds:si -> "=HHHH-HHHH". Out cx=lo seg, dx=hi seg, CF=1 if ok.
parse_range:
        lodsb
        cmp     al, '='
        jne     .rno
        call    parse_hex4
        jnc     .rno
        mov     cx, bx
        lodsb
        cmp     al, '-'
        jne     .rno
        call    parse_hex4
        jnc     .rno
        mov     dx, bx
        stc
        ret
.rno:
        clc
        ret

; parse_hex4: ds:si -> exactly 4 hex digits -> bx, CF=1 if ok, si advanced.
parse_hex4:
        push    cx
        mov     cx, 4
        xor     bx, bx
.h4:
        mov     al, [si]
        call    hexval
        jnc     .h4bad
        shl     bx, 1
        shl     bx, 1
        shl     bx, 1
        shl     bx, 1
        or      bl, al
        inc     si
        loop    .h4
        pop     cx
        stc
        ret
.h4bad:
        pop     cx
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
