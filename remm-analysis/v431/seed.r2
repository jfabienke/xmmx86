e scr.color=0
e asm.lines=false
e anal.in=raw
e anal.hasnext=false
# --- driver entry points ---
af sub_strategy @ 0x300
af sub_dev_dispatch @ 0x30b
af ems_int67_handler @ 0x3a2
af sub_dev_init @ 0x21bb
af sub_dev_done_stub @ 0x35d
af sub_dev_ok_stub @ 0x361
# --- EMS 4.0 function handlers (index = func-0x40) ---
af ems40_get_status @ 0x3ed
af ems41_get_pageframe @ 0x3f2
af ems42_unalloc_count @ 0x3fd
af ems43_alloc_pages @ 0x40c
af ems44_map_page @ 0x48d
af ems45_dealloc @ 0x4bf
af ems46_get_version @ 0x54b
af ems47_save_pagemap @ 0x573
af ems48_restore_pagemap @ 0x5c6
af ems49_reserved @ 0x188b
af ems4A_reserved @ 0x18b1
af ems4B_handle_count @ 0x612
af ems4C_handle_pages @ 0x635
af ems4D_all_handle_pages @ 0x64d
af ems4E_pagemap_set @ 0x67c
af ems4F_partial_pagemap @ 0x6b8
af ems50_map_multiple @ 0x735
af ems51_realloc_pages @ 0x7c7
af ems52_handle_attr @ 0x898
af ems53_handle_name @ 0x8f7
af ems54_handle_dir @ 0x960
af ems55_alter_map_jump @ 0x9cd
af ems56_alter_map_call @ 0xa13
af ems57_move_exchange @ 0xb02
af ems58_mappable_addrs @ 0x10ea
af ems59_hardware_config @ 0x1119
af ems5A_alloc_raw @ 0x113f
af ems5B_alt_map_regs @ 0x115b
af ems5C_warmboot_prep @ 0x1368
af ems5D_os_functions @ 0x1374
# discover callees recursively
aac
aac
aac
