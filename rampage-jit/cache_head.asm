;============================================================================
; cache_head.asm - entry head for the SEPARATE RAM-board caching blob (#79)
;
; The RAM-board caching path (extended-configurable ISA board served as a slower
; XMS extent, ISA_BOARD_MEMORY.md §6) is built as its own base-0 raw-bin blob
; (cache_* + the board JIT recognizer), distinct from the XMS engine blob and
; from the EMS blob. The low stub places it ONLY when INIT recognizes a board on
; a tier-1/2 (286+) machine; with no board the whole blob (code+data+BSS, its own
; DGROUP) is never made resident -- it is reclaimed, so a board-less machine
; carries ZERO caching bytes. A separate blob is required for the same reason as
; EMS: Watcom keeps near data/BSS in DGROUP, so only an independent DGROUP
; reclaims cleanly. Caching is tier-exclusive with EMS (tier-0 -> EMS column;
; tier-1/2 -> board-as-slow-extent), so the two blobs are never both resident.
;
; Fixed entry offsets at the blob base (the stub/engine target these by offset,
; an ABI mirroring ems_head.asm / xmmeng.asm's eng_base):
;   offset 0  CACHE_OFF_SEED   - lazy seed: size the slow extent (engine-driven)
;   offset 3  CACHE_OFF_DETECT - INIT probe: cache_detect_board(tier); AX != 0
;                                iff a board answers
;
; Like EMS, recognition is split from sizing because the mover is unsafe at
; CONFIG.SYS INIT (a mover call there hangs the kernel, #64/#66):
;   - DETECT runs at INIT and calls only bd_detect (pure I/O + const tables, NO
;     mover, no manager state) to make the keep/reclaim decision.
;   - SEED runs LATER, driven by the resident engine on the first XMS call once
;     g_xfer is up and the engine has wired the cache_seam mover pair + poked the
;     [base,bound] search window; it walk-and-tests the board's linear extent.
;============================================================================
        bits 16
        cpu  286                        ; caching is tier-1/2 (286+); entry code
                                        ; itself is an 8086-safe subset

        segment _TEXT  public class=CODE  use16
        segment _ITEXT public class=ITEXT use16
        segment _DATA  public class=DATA  use16
        segment _BSS   public class=BSS   use16
        group DGROUP _TEXT _ITEXT _DATA _BSS

        segment _TEXT

        extern cache_detect_board_      ; cache_init.c - int cache_detect_board(int tier)
        extern cache_seed_              ; cache_init.c - void cache_seed(void)
        extern cache_board_move_        ; cache_move.c - void cache_board_move(void) (Phase 4)
        extern cache_uma_pin_           ; cache_init.c - unsigned long cache_uma_pin(int tier) (#73)
        extern _g_cache_cfg             ; cache_seam.c - struct cache_cfg (cache_abi.h)

;----------------------------------------------------------------------------
; Entry table at the blob base (offset 0). `strict near` forces the 3-byte E9
; form (NASM would otherwise shrink a forward `jmp near` to a 2-byte EB), so the
; stub's CACHE_OFF_* byte offsets stay deterministic. Offset 6 publishes the
; near offset of the cache_cfg struct (CACHE_OFF_CFGPTR) so the engine can wire
; the mover seam + search window + read back the size without a fixed data
; offset. The dw is jumped over (never executed).
;----------------------------------------------------------------------------
cache_blob_base:
        jmp     strict near cache_seed_entry    ; offset 0  (CACHE_OFF_SEED)
        jmp     strict near cache_detect_thunk  ; offset 3  (CACHE_OFF_DETECT)
        dw      _g_cache_cfg                    ; offset 6  (CACHE_OFF_CFGPTR)
        jmp     strict near cache_move_entry    ; offset 8  (CACHE_OFF_MOVE, Phase 4)
        jmp     strict near cache_umapin_thunk  ; offset 11 (CACHE_OFF_UMAPIN, #73)

;----------------------------------------------------------------------------
; cache_detect_thunk: the stub far-calls this at INIT to decide keep vs reclaim.
; Runs I/O-only recognition (bd_detect) on the blob's private stack -- no manager
; state, no mover, so it is safe during CONFIG.SYS device init. The tier is in
; [cs:g_cache_tier], poked by the stub before the call (default 1). Returns
; AX = 0 (no board -> reclaim the blob) / nonzero (board -> keep it). DS/ES are
; left = blob seg (the caller restores its own).
;----------------------------------------------------------------------------
cache_detect_thunk:
        pushf
        cli
        cld
        mov     [cs:g_cache_tier], al   ; stash the tier the stub passed (AL) before AX is reused
        mov     [cs:cache_isave_ss], ss
        mov     [cs:cache_isave_sp], sp
        mov     ax, cs
        mov     ss, ax
        mov     sp, cache_init_stack_top
        mov     ds, ax
        mov     es, ax
        mov     al, [g_cache_tier]
        cbw                             ; AX = tier
        call    cache_detect_board_     ; int cache_detect_board(int tier)
        cli
        mov     ss, [cache_isave_ss]
        mov     sp, [cache_isave_sp]
        popf
        retf                            ; AX = 0 none / nonzero keep

cache_umapin_thunk:
        pushf
        cli
        cld
        mov     [cs:g_cache_tier], al   ; stash the tier (AL) before AX is reused
        mov     [cs:cache_isave_ss], ss
        mov     [cs:cache_isave_sp], sp
        mov     ax, cs
        mov     ss, ax
        mov     sp, cache_init_stack_top
        mov     ds, ax
        mov     es, ax
        mov     al, [g_cache_tier]
        cbw                             ; AX = tier
        call    cache_uma_pin_          ; unsigned long cache_uma_pin(int tier) -> DX:AX
        cli
        mov     ss, [cache_isave_ss]
        mov     sp, [cache_isave_sp]
        popf
        retf                            ; DX:AX = (pool_pages << 16) | claim_seg

cache_seed_entry:
        pushf
        cli
        cld
        mov     [cs:cache_isave_ss], ss
        mov     [cs:cache_isave_sp], sp
        mov     bp, sp
        mov     dx, [bp]                ; saved caller FLAGS
        mov     ax, cs
        mov     ss, ax
        mov     sp, cache_init_stack_top
        mov     ds, ax
        mov     es, ax
        test    dh, 02h
        jz      .seed_nosti
        sti
.seed_nosti:
        call    cache_seed_             ; void cache_seed(void)
        cli
        mov     ss, [cache_isave_ss]
        mov     sp, [cache_isave_sp]
        popf
        retf

;----------------------------------------------------------------------------
; cache_move_entry: runtime windowed XMS Move over the bank-switched board.
; Preserves caller IF/DF (never forces STI) and saves caller SS:SP on the
; private stack.
;----------------------------------------------------------------------------
cache_move_entry:
        pushf
        cli
        cld
        mov     bx, ss
        mov     dx, sp
        mov     bp, sp
        mov     cx, [bp]                ; saved caller FLAGS
        mov     ax, cs
        mov     ss, ax
        mov     sp, cache_init_stack_top
        push    bx                      ; caller SS
        push    dx                      ; caller SP
        mov     ds, ax
        mov     es, ax
        test    ch, 02h                 ; re-enable IF only if caller had IF=1
        jz      .mv_nosti
        sti
.mv_nosti:
        call    cache_board_move_       ; void cache_board_move(void)
        cli
        pop     dx
        pop     bx
        mov     ss, bx
        mov     sp, dx
        popf
        retf

;----------------------------------------------------------------------------
; Initialised DATA
;----------------------------------------------------------------------------
        segment _DATA
g_cache_tier    db 1                    ; detected tier (1/2), poked by the stub

;----------------------------------------------------------------------------
; Blob BSS
;----------------------------------------------------------------------------
        segment _BSS
        alignb 2
cache_isave_ss:     resw 1
cache_isave_sp:     resw 1
cache_init_stack:   resb 512
cache_init_stack_top:
