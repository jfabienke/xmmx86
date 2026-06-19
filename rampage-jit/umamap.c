/*============================================================================
 * umamap.c - UMA classifier (no provider dependency; pure classification)
 *============================================================================*/

#include "umamap.h"

unsigned int uma_block_seg(int idx)
{
    return UMA_FIRST_SEG + (unsigned int)idx * UMA_BLOCK_PARA;
}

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

    /* 2. option-ROM scan across C0000-EFFFF on 2 KB (0x80-para) boundaries */
    seg = 0xC000u;
    while (seg < 0xF000u) {
        if (uma_read(seg, 0) == 0x55 && uma_read(seg, 1) == 0xAA) {
            unsigned int len512 = uma_read(seg, 2);
            if (len512 > 0 && rom_checksum_ok(seg, len512)) {
                unsigned int paras = ((len512 * 512u) + 15u) / 16u;
                unsigned int endseg = (seg + paras + (UMA_BLOCK_PARA - 1u))
                                      & ~(UMA_BLOCK_PARA - 1u);   /* round to 16K */
                unsigned int s;
                for (s = seg; s < endseg && s < 0xF000u; s += UMA_BLOCK_PARA)
                    mark(m, s, UMA_OPTION_ROM);
                seg = (seg + paras + 0x7Fu) & ~0x7Fu;             /* past ROM, 2K aln */
                continue;
            }
        }
        seg += 0x80u;
    }

    /* 3. classify remaining C0000-EFFFF blocks by write/read-back */
    for (i = 0; i < UMA_BLOCKS; i++) {
        if (m->cls[i] != UMA_UNKNOWN) continue;
        {
            unsigned int s = uma_block_seg(i);
            if (uma_probe_writable(s))         m->cls[i] = UMA_RAM;   /* occupied */
            else if (uma_read(s, 0) == 0xFF)   m->cls[i] = UMA_EMPTY; /* open bus */
            else                               m->cls[i] = UMA_OPTION_ROM; /* ROM-like */
        }
    }

    /* 4. user excludes override */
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
