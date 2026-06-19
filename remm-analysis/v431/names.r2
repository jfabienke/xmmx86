e scr.color=0
e asm.lines=false
e anal.in=raw
e anal.hasnext=false
# ---------- roots ----------
af L0_strategy 0x300
af L0_dev_dispatch 0x30b
af L0_int67_handler 0x3a2
af INIT_main 0x21bb
af dev_done_stub 0x35d
af dev_ok_stub 0x361
# ---------- EMS 4.0 standard function handlers ----------
af ems40_get_status 0x3ed
af ems41_get_pageframe 0x3f2
af ems42_unalloc_count 0x3fd
af ems43_alloc_pages 0x40c
af ems44_map_page 0x48d
af ems45_dealloc 0x4bf
af ems46_get_version 0x54b
af ems47_save_pagemap 0x573
af ems48_restore_pagemap 0x5c6
af ems4B_handle_count 0x612
af ems4C_handle_pages 0x635
af ems4D_all_handle_pages 0x64d
af ems4E_pagemap_set 0x67c
af ems4F_partial_pagemap 0x6b8
af ems50_map_multiple 0x735
af ems51_realloc_pages 0x7c7
af ems52_handle_attr 0x898
af ems53_handle_name 0x8f7
af ems54_handle_dir 0x960
af ems55_alter_map_jump 0x9cd
af ems56_alter_map_call 0xa13
af ems57_move_exchange 0xb02
af ems58_mappable_addrs 0x10ea
af ems59_hardware_config 0x1119
af ems5A_alloc_raw 0x113f
af ems5B_alt_map_regs 0x115b
af ems5C_warmboot_prep 0x1368
af ems5D_os_functions 0x1374
af ems49_get_pagemap_v3 0x188b
af ems4A_pagemap_jump_v3 0x18b1
# ---------- AST private/extended handler (funcs 0x60-0x6B) ----------
af ast_ext_validate 0x18ff
# ---------- leaves: board I/O + tables ----------
af leaf_con_putc 0x4000
af leaf_board_commit 0x1cb7
af leaf_handle_lookup 0x146c
af leaf_bitmap_ptrmask 0x1424
af leaf_bios_machine 0x4233
af leaf_memtest_cell 0x2503
af leaf_msg_skip 0x2425
af leaf_hname_xlate 0x1ac6
# ---------- tier1 ----------
af con_puts 0x400b
af bitmap_test 0x1438
af page_alloc_mark 0x1445
af page_free_mark 0x1459
af map_one_page 0x15f2
af count_active_handles 0x61d
af unmap_all_windows 0x185e
af unmap_all_wrap 0x1858
af dealloc_adjust_handles 0x530
af map_page_list_phys 0x792
af map_page_list_seg 0x75e
# ---------- tier2 ----------
af save_page_map 0x16c1
af restore_page_map 0x178c
af map_from_saved 0xfeb
af save_one_window 0x1408
af restore_one_window 0x1416
af handle_page_iter 0x148d
af alter_map_worker 0x9e3
af pagemap_set_thunk 0x674
# ---------- INIT cluster ----------
af cmdline_parser 0x2893
af status_color_out 0x4189
af mem_size_probe 0x1852
# ---------- move/exchange linear-addr helpers ----------
af lin_addr_conv 0x1000
af lin_addr_ems 0x1005
af lin_addr_conv2 0x1021
af lin_addr_ems2 0x1026
aac
aac
echo ===NAMED CALLGRAPH===
aflm
