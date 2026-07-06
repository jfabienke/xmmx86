#!/usr/bin/env python3
# mkpcidata.py - extract PCI chipset shadow-RAM facts from a reference driver
# binary and emit them as XMMx86 C data (ck_pci_data.h).
#
# This is an interoperability-RE tool (EU SW Directive Art. 5-6): it reads the
# *hardware register facts* (chipset PCI ID -> shadow-enable register/mask map)
# out of a vendor driver's data tables and re-expresses them in XMMx86's own
# struct format. It ships none of the driver's code. The source binary stays
# gitignored under artifacts/; the emitted facts are tracked like the hand-RE'd
# register writes already in ck286.c.
#
# Reference layout (see docs/re/umbpci/umbpci-red.md):
#   Detection table @ 0x0EFC: 284 x 33-byte records
#     u16 vendor, u16 device, u16 disambig, u16 desc_ptr,
#     u8 flag8, u8 0, u8 flag10, u8 0, 21B name
#   Descriptor @ desc_ptr: region records terminated by a zero word
#     [00][seg_hi][u16 reclen] then 4-byte ops [reg_lo][dev_flag][and][or],
#     op list ends at a 00 00 op; reclen == 4 + 4*n_ops + 2
#
# Usage: mkpcidata.py <UMBPCI.SYS> > rampage-jit/ck_pci_data.h

import sys, struct, hashlib

TABLE_OFF = 0x0EFC
REC_SIZE  = 33
N_RECORDS = 284
REJECT_PTR = 0x3460          # the 00 00 terminator = "shadow nothing"

def u16(b, o): return b[o] | (b[o+1] << 8)

def parse_descriptor(b, ptr):
    """Return list of region-records: (seg_hi, [(reg,dev,and,or)...])."""
    recs = []
    si = ptr
    while True:
        w0 = u16(b, si)
        if w0 == 0:
            break
        if (w0 & 0xFF) != 0:
            raise ValueError("bad region word %04x at %04x" % (w0, si))
        seg_hi = w0 >> 8
        # F0000+ is the system-BIOS shadow, never a UMB target. UMBPCI keeps
        # F-records with an overshooting reclen (harmless there since ES never
        # reaches F000); we stop at the E/F boundary and shadow only C0000-EFFFF.
        if seg_hi >= 0xF0:
            break
        reclen = u16(b, si + 2)
        ops = []
        oi = si + 4
        while True:
            ow = u16(b, oi)
            if ow == 0:
                break
            reg, dev, andm, orm = b[oi], b[oi+1], b[oi+2], b[oi+3]
            ops.append((reg, dev, andm, orm))
            oi += 4
        expect = 4 + 4*len(ops) + 2
        if reclen != expect:
            sys.stderr.write("warn: reclen %d != %d at %04x\n" % (reclen, expect, si))
        recs.append((seg_hi, ops))
        si += reclen
    return recs

def main():
    path = sys.argv[1]
    with open(path, "rb") as f:
        b = f.read()
    sha = hashlib.sha256(b).hexdigest()

    chips = []            # (vendor, device, disambig, desc_ptr, flag8, flag10, name)
    ptrs = {}             # desc_ptr -> descriptor index (dedup)
    descs = []            # list of parsed descriptors (list of recs)
    max_ops = 0

    for i in range(N_RECORDS):
        o = TABLE_OFF + i*REC_SIZE
        vendor, device, disambig, ptr = u16(b,o), u16(b,o+2), u16(b,o+4), u16(b,o+6)
        flag8, flag10 = b[o+8], b[o+10]
        name = b[o+12:o+12+21].split(b'\x24')[0].split(b'\x00')[0].decode('latin1').strip()
        if vendor == 0:
            break
        if ptr == REJECT_PTR:
            desc_idx = 0xFF
        else:
            if ptr not in ptrs:
                d = parse_descriptor(b, ptr)
                ptrs[ptr] = len(descs)
                descs.append(d)
                for _, ops in d:
                    max_ops = max(max_ops, len(ops))
            desc_idx = ptrs[ptr]
        chips.append((vendor, device, disambig, desc_idx, flag8, flag10, name))

    # ---- emit ----
    out = sys.stdout.write
    out("/* ck_pci_data.h - PCI-chipset shadow-RAM facts (GENERATED, do not edit).\n")
    out(" * Emitted by tools/mkpcidata.py from a reference driver binary\n")
    out(" *   sha256 %s\n" % sha)
    out(" * Interop RE of hardware register facts (EU SW Directive Art. 5-6):\n")
    out(" * chipset PCI ID -> shadow-enable (config register, mask) map. See\n")
    out(" * docs/re/umbpci/umbpci-red.md. %d chips, %d descriptors, max %d ops/region.\n"
        % (len(chips), len(descs), max_ops))
    out(" */\n#ifndef CK_PCI_DATA_H\n#define CK_PCI_DATA_H\n\n")
    out("#define PCI_MAX_OPS %d\n" % max_ops)
    out("#define PCI_N_CHIPS %d\n" % len(chips))
    out("#define PCI_N_DESCS %d\n" % len(descs))
    out("#define PCI_DESC_REJECT 0xFF\n\n")
    out("typedef struct { unsigned char reg, dev, andm, orm; } pci_op_t;\n")
    out("typedef struct { unsigned char seg_hi, n_ops; pci_op_t ops[PCI_MAX_OPS]; } pci_rec_t;\n")
    out("typedef struct { const pci_rec_t *recs; unsigned char n_recs; } pci_desc_t;\n")
    out("typedef struct { unsigned int vendor, device, disambig;\n"
        "                 unsigned char desc, flag8, flag10; } pci_chip_t;\n\n")

    # descriptors
    for di, d in enumerate(descs):
        out("static const pci_rec_t pci_d%d[] = {\n" % di)
        for seg_hi, ops in d:
            opstr = ", ".join("{0x%02X,%d,0x%02X,0x%02X}" % (r,dv,a,o) for (r,dv,a,o) in ops)
            out("  {0x%02X,%d,{%s}},\n" % (seg_hi, len(ops), opstr))
        out("};\n")
    out("\nstatic const pci_desc_t pci_desc[PCI_N_DESCS] = {\n")
    for di, d in enumerate(descs):
        out("  {pci_d%d, %d},\n" % (di, len(d)))
    out("};\n\n")

    # chip table
    out("static const pci_chip_t pci_chip[PCI_N_CHIPS] = {\n")
    for (v, dv, da, idx, f8, f10, nm) in chips:
        idxs = "PCI_DESC_REJECT" if idx == 0xFF else str(idx)
        out("  {0x%04X,0x%04X,0x%04X,%s,%d,%d}, /* %s */\n"
            % (v, dv, da, idxs, f8, f10, nm.replace("*","")))
    out("};\n\n#endif /* CK_PCI_DATA_H */\n")

    sys.stderr.write("emitted %d chips, %d descriptors, max_ops=%d\n"
                     % (len(chips), len(descs), max_ops))

if __name__ == "__main__":
    main()
