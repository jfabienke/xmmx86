# Intel Above Board Plus 8 EMM.SYS — function names (radare2)
# Usage:  r2 -a x86 -b 16 -i names.r2 plus8/ABOVEBP8/EMM.SYS
aaa
# --- device lifecycle / root ---
afn device_init 0x6e58
# --- INT 67h EMS API dispatcher (seg 0x6E5:0x00CC); 32-entry jump table @ 0xFD ---
af @ 0x6f1c
afn ems_int67_dispatch 0x6f1c
CCu "sub ah,0x40; test ah,0xe0; jmp cs:[bx+0xfd] (32 LIM-4.0 fns); err ah=84h" @ 0x6f20
# --- INT 67h EMS API handler is installed via vector write @0x6eeb (offset/seg
#     from [0x50ae]/[0x50b0]); annotate the install site
CCu "installs INT 67h vector (0x19C) = [0x50ae]:[0x50b0]" @ 0x6eeb
# --- board-operation byte-code interpreter (10-case table @ 0xf76) ---
afn board_op_interp 0x7da4
CCu "byte-code VM: lodsb stream, 0xFF escape, opcode<=9 -> jmp [bx+0xf76]" @ 0x7dc2
# --- page-map routine + EMS 4.0 context copy ---
afn ems_map_page 0x89fd
CCu "out dx,al: port=(desc&0x36F0)+base[0x4F2A], al=page#|enable(0x80)" @ 0x8ab9
# --- NMI critical-section pair (wrap map+copy) ---
afn nmi_guard_enter 0x975d
afn nmi_guard_leave 0x978c
# --- hardware I/O leaves (PIT/refresh/NMI/CMOS) ---
afn io_nmi_refresh_ctl_a 0x834a
afn io_nmi_refresh_ctl_b 0x8308
