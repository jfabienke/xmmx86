/*============================================================================
 * umamap.c - UMA classifier (no provider dependency; pure classification)
 *============================================================================*/

#include "umamap.h"

unsigned int uma_block_seg(int idx)
{
    return UMA_FIRST_SEG + (unsigned int)idx * UMA_BLOCK_PARA;
}

#ifndef CHIP_MIN
const char *uma_class_name(uma_class_t c)
{
    switch (c) {
    case UMA_EMPTY:      return "empty";
    case UMA_RAM:        return "ram";
    case UMA_OPTION_ROM: return "optROM";
    case UMA_SYSTEM_ROM: return "sysROM";
    case UMA_VIDEO:      return "video";
    case UMA_EXCLUDED:   return "excl";
    default:             return "?";
    }
}
#endif

static int seg_to_idx(unsigned int seg)
{
    if (seg < UMA_FIRST_SEG) return -1;
    {
        int idx = (int)((seg - UMA_FIRST_SEG) / UMA_BLOCK_PARA);
        return (idx < UMA_BLOCKS) ? idx : -1;
    }
}

static void mark(uma_map_t *m, unsigned int seg, uma_class_t c)
{
    int idx = seg_to_idx(seg);
    if (idx >= 0) m->cls[idx] = c;
}

/* 8-bit checksum over an option ROM's declared image must be 0. */
static int rom_checksum_ok(unsigned int seg, unsigned int len512)
{
    unsigned long n = (unsigned long)len512 * 512u, i;
    unsigned char sum = 0;
    for (i = 0; i < n; i++)
        sum = (unsigned char)(sum + uma_read(seg + (unsigned int)(i >> 4),
                                             (unsigned int)(i & 0x0F)));
    return sum == 0;
}

void uma_scan(uma_map_t *m, const unsigned int *excludes, int n_excludes)
{
    int i;
    unsigned int seg;

    /* 1. region defaults */
    for (i = 0; i < UMA_BLOCKS; i++) {
        unsigned int s = uma_block_seg(i);
        if (s < 0xC000u)        m->cls[i] = UMA_VIDEO;       /* A0000-BFFFF */
        else if (s >= 0xF000u)  m->cls[i] = UMA_SYSTEM_ROM;  /* F0000-FFFFF */
        else                    m->cls[i] = UMA_UNKNOWN;     /* C0000-EFFFF */
    }

    /* 2. apply user excludes BEFORE probing so excluded adapter MMIO/RAM is
     *    never touched by uma_probe_writable()! */
    for (i = 0; i < n_excludes; i++)
        mark(m, excludes[i], UMA_EXCLUDED);

    /* 3. option-ROM scan across C0000-EFFFF on 2 KB (0x80-para) boundaries.
     *    NEVER read excluded blocks (user /EXCLUDE= may protect sensitive MMIO
     *    with read side effects!). Use 32-bit unsigned long for paras/endseg so
     *    64 KB Option ROMs (len512 == 128) NEVER overflow 16-bit int to 0! */
    seg = 0xC000u;
    while (seg < 0xF000u) {
        int bidx = seg_to_idx(seg);
        if (bidx >= 0 && m->cls[bidx] == UMA_EXCLUDED) {
            seg = (unsigned int)((seg + UMA_BLOCK_PARA) & ~(UMA_BLOCK_PARA - 1u));
            continue;
        }
        if (uma_read(seg, 0) == 0x55 && uma_read(seg, 1) == 0xAA) {
            unsigned int len512 = uma_read(seg, 2);
            if (len512 > 0) {
                unsigned long paras  = (unsigned long)len512 << 5;   /* * 32 paras (512/16) */
                unsigned long endseg = ((unsigned long)seg + paras + (UMA_BLOCK_PARA - 1UL))
                                       & ~((unsigned long)UMA_BLOCK_PARA - 1UL);
                unsigned long s, nextseg;
                int hits_excl = 0;
                /* Reject declared lengths exceeding 1 MB (prevents 16-bit seg wrap)
                 * and check exclusions across the FULL span up to 0x10000 (HR5). */
                if ((unsigned long)seg + paras > 0x10000UL) {
                    hits_excl = 1;
                } else {
                    for (s = (unsigned long)seg; s < endseg && s < 0x10000UL; s += UMA_BLOCK_PARA) {
                        int xi = seg_to_idx((unsigned int)s);
                        if (xi >= 0 && m->cls[xi] == UMA_EXCLUDED) { hits_excl = 1; break; }
                    }
                }
                if (!hits_excl && rom_checksum_ok(seg, len512)) {
                    for (s = (unsigned long)seg; s < endseg && s < 0xF000UL; s += UMA_BLOCK_PARA)
                        mark(m, (unsigned int)s, UMA_OPTION_ROM);
                    nextseg = ((unsigned long)seg + paras + 0x7FUL) & ~0x7FUL;
                    if (nextseg >= 0xF000UL || nextseg <= (unsigned long)seg) break;
                    seg = (unsigned int)nextseg;
                    continue;
                }
            }
        }
        seg += 0x80u;
    }

    /* 4. classify remaining C0000-EFFFF blocks by write/read-back and multi-offset
     *    open-bus check (catches 128 KB Flash BIOS E000 blocks whose offset 0 is
     *    erased 0xFF and mid-block 8 KB NIC shared RAM). */
    for (i = 0; i < UMA_BLOCKS; i++) {
        if (m->cls[i] != UMA_UNKNOWN) continue;
        {
            static const unsigned int offs[6] = {
                0x0000u, 0x0100u, 0x1000u, 0x2000u, 0x3000u, 0x3FF0u
            };
            unsigned int s = uma_block_seg(i);
            int all_ff = 1, k;
            if (uma_probe_writable(s)) {
                m->cls[i] = UMA_RAM;
            } else {
                for (k = 0; k < 6; k++) {
                    if (uma_read(s, offs[k]) != 0xFFu) { all_ff = 0; break; }
                }
                m->cls[i] = all_ff ? UMA_EMPTY : UMA_OPTION_ROM;
            }
        }
    }

    /* 5. re-apply user excludes so ROM scan cannot override explicit excludes */
    for (i = 0; i < n_excludes; i++)
        mark(m, excludes[i], UMA_EXCLUDED);
}

int uma_umb_candidates(const uma_map_t *m, unsigned int *out, int max)
{
    int i, n = 0;
    for (i = 0; i < UMA_BLOCKS && n < max; i++)
        if (m->cls[i] == UMA_EMPTY)
            out[n++] = uma_block_seg(i);
    return n;
}
