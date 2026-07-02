#!/usr/bin/env python3
"""mkfrag.py - assemble the board-primitive fragment templates and generate
board_frags.h (byte blobs + slot tables + role tables).

Model: the 3com-pktdrv sentinel pipeline (its tools/mkfrag.py), adapted for
XMMx86's per-call values: unlike a packet driver whose one immediate (io_base)
is patched once at compose time, our slots (port, page, attr...) change on
every map call -- so fragments here are TEMPLATES, and the runtime
frag-synthesizer (board.c) re-applies the slot table with values computed from
(board_descriptor, window, page) on each call.

Discipline (the part that makes this safer than hand-encoded EMIT_BYTE C):
  - each template is natural NASM, assembled flat (-f bin, org 0);
  - every patch slot is a SENTINEL immediate declared in FRAGS below;
  - the scanner requires EXACTLY ONE occurrence of each sentinel in the
    assembled bytes -- editing a template can never silently move or duplicate
    a slot; the build fails loudly instead.

Shapes (4) x roles (9): the same 10-byte single-OUT shape serves the
consecutive map, the high-offset map, and every single-OUT unmap; the roles
table binds each (family x map/unmap) to a shape plus one value-id per slot.
Value-ids are computed in board.c frag_synthesize() -- keep VID_* in sync with
the V_* enum there (board.h).

Usage: mkfrag.py <fragdir> <outfile.h> [--dump]
"""

import subprocess
import sys
import tempfile
import os

IMM8, IMM16 = 0, 1

# Sentinels: imm16 values and imm8 values chosen off the template opcode set
# {9C FA BA B0 B8 EE EF 42 9D C3 01} and off each other's bytes. The scanner
# still asserts global uniqueness per slot, so a collision fails the build.
S16 = [0xE3A7, 0xE4A8, 0xE5A9, 0xE6AA]   # imm16 sentinel pool (per template)
S8  = [0xD1, 0xD2, 0xD3, 0xD4]           # imm8  sentinel pool (per template)

# FRAGS: template file -> shape name + ordered slot declarations.
# Slot = (slot_name, kind, sentinel). Order here defines slot index order and
# must match the role vid lists below.
FRAGS = [
    ("out1.asm",  "OUT1",  [("port", IMM16, S16[0]), ("val", IMM8, S8[0])]),
    ("out1c.asm", "OUT1C", [("port", IMM16, S16[0]), ("val", IMM8, S8[0]),
                            ("commit_port", IMM16, S16[1])]),
    ("king3.asm", "KING3", [("sel_port", IMM16, S16[0]), ("sel", IMM8, S8[0]),
                            ("lo", IMM8, S8[1]), ("hi", IMM8, S8[2])]),
    ("ast4.asm",  "AST4",  [("map_port", IMM16, S16[0]), ("winsel", IMM8, S8[0]),
                            ("attr", IMM8, S8[1]), ("base_port", IMM16, S16[1]),
                            ("pagereg", IMM16, S16[2]), ("commit_port", IMM16, S16[3])]),
    ("idx2.asm",  "IDX2",  [("mar_port", IMM16, S16[0]), ("mar_val", IMM8, S8[0]),
                            ("data_port", IMM16, S16[1]), ("page_val", IMM16, S16[2])]),
]

# ROLES: (role_name, shape, [value-id per slot, matching the shape's slot order]).
# VID_* names are emitted as-is; board.c's V_* enum must define them.
ROLES = [
    ("R_MAP_CONSEC",         "OUT1",  ["VID_PORT_CONSEC",  "VID_VAL_PAGEBIAS"]),
    ("R_MAP_CONSEC_COMMIT",  "OUT1C", ["VID_PORT_CONSEC",  "VID_VAL_PAGEBIAS", "VID_PORT_COMMIT"]),
    ("R_MAP_HIGHOFF",        "OUT1",  ["VID_PORT_HIGHOFF", "VID_VAL_PAGEATTR"]),
    ("R_MAP_KINGSTON",       "KING3", ["VID_PORT_KSEL", "VID_KWIN", "VID_KPAGE_LO", "VID_KPAGE_HI"]),
    ("R_MAP_AST",            "AST4",  ["VID_PORT_ASTMAP", "VID_AST_WINSEL", "VID_AST_ATTR",
                                       "VID_PORT_ASTBASE", "VID_AST_PAGEREG", "VID_PORT_ASTCOMMIT"]),
    ("R_UNMAP_CONSEC",        "OUT1",  ["VID_PORT_CONSEC",  "VID_VAL_UNMAP"]),
    ("R_UNMAP_CONSEC_COMMIT", "OUT1C", ["VID_PORT_CONSEC",  "VID_VAL_UNMAP", "VID_PORT_COMMIT"]),
    ("R_UNMAP_HIGHOFF",       "OUT1",  ["VID_PORT_HIGHOFF", "VID_VAL_UNMAP"]),
    ("R_UNMAP_KINGSTON",      "KING3", ["VID_PORT_KSEL", "VID_KWIN", "VID_CONST_FF", "VID_CONST_03"]),
    ("R_MAP_INDEXDATA",       "IDX2",  ["VID_PORT_HL_MAR", "VID_HL_MARVAL", "VID_PORT_HL_DATA", "VID_HL_PAGE"]),
    ("R_UNMAP_INDEXDATA",     "IDX2",  ["VID_PORT_HL_MAR", "VID_HL_MARVAL", "VID_PORT_HL_DATA", "VID_HL_UNMAP"]),
]

MAX_SLOTS = 6


def assemble(fragdir, fname):
    src = os.path.join(fragdir, fname)
    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as t:
        out = t.name
    try:
        r = subprocess.run(["nasm", "-f", "bin", src, "-o", out],
                           capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit("mkfrag: nasm failed on %s:\n%s" % (fname, r.stderr))
        with open(out, "rb") as f:
            return f.read()
    finally:
        os.unlink(out)


def find_slot(data, kind, sentinel, fname, slot_name):
    if kind == IMM16:
        needle = bytes([sentinel & 0xFF, (sentinel >> 8) & 0xFF])
    else:
        needle = bytes([sentinel & 0xFF])
    offs = [i for i in range(len(data) - len(needle) + 1)
            if data[i:i + len(needle)] == needle]
    if len(offs) != 1:
        sys.exit("mkfrag: %s slot '%s': expected exactly 1 occurrence of "
                 "sentinel 0x%X, found %d -- template edit moved or duplicated "
                 "a slot" % (fname, slot_name, sentinel, len(offs)))
    return offs[0]


def main():
    args = [a for a in sys.argv[1:] if a != "--dump"]
    dump = "--dump" in sys.argv
    if len(args) != 2:
        sys.exit("usage: mkfrag.py <fragdir> <outfile.h> [--dump]")
    fragdir, outfile = args

    shapes = []          # (shape_name, bytes, [(slot_name, kind, off)])
    for fname, shape, slots in FRAGS:
        data = assemble(fragdir, fname)
        resolved = [(n, k, find_slot(data, k, s, fname, n)) for (n, k, s) in slots]
        shapes.append((shape, data, resolved))
        if dump:
            print("%-6s %2d B  %s" % (shape, len(data),
                                      " ".join("%02X" % b for b in data)))
            for (n, k, off) in resolved:
                print("        slot %-12s %-5s @ +%d"
                      % (n, "imm16" if k == IMM16 else "imm8", off))

    shape_index = {s[0]: i for i, s in enumerate(shapes)}

    L = []
    L.append("/* Generated by tools/mkfrag.py from the frag/ templates -- DO NOT EDIT.")
    L.append(" * Byte templates + slot tables + role tables for the board map/unmap")
    L.append(" * primitives (see docs/JIT_FRAGMENTS.md). Included ONLY by board.c. */")
    L.append("#ifndef BOARD_FRAGS_H")
    L.append("#define BOARD_FRAGS_H")
    L.append("")
    L.append("#define FRAG_MAX_SLOTS %d" % MAX_SLOTS)
    L.append("#define FRAG_KIND_IMM8  0")
    L.append("#define FRAG_KIND_IMM16 1")
    L.append("")
    for i, (shape, data, _) in enumerate(shapes):
        L.append("#define FRAG_SHAPE_%s %d" % (shape, i))
    L.append("")
    for shape, data, _ in shapes:
        L.append("static const unsigned char frag_bytes_%s[%d] = {"
                 % (shape.lower(), len(data)))
        L.append("    " + ", ".join("0x%02X" % b for b in data))
        L.append("};")
    L.append("")
    L.append("typedef struct { unsigned char off; unsigned char kind; } frag_slot_t;")
    for shape, _, resolved in shapes:
        L.append("static const frag_slot_t frag_slots_%s[%d] = {" % (shape.lower(), len(resolved)))
        L.append("    " + ", ".join("{%d, %d}" % (off, k) for (_, k, off) in resolved)
                 + "   /* " + " ".join(n for (n, _, _) in resolved) + " */")
        L.append("};")
    L.append("")
    L.append("typedef struct {")
    L.append("    const unsigned char *bytes;")
    L.append("    const frag_slot_t   *slots;")
    L.append("    unsigned char        len;")
    L.append("    unsigned char        nslots;")
    L.append("} frag_shape_t;")
    L.append("static const frag_shape_t frag_shapes[%d] = {" % len(shapes))
    for shape, data, resolved in shapes:
        s = shape.lower()
        L.append("    { frag_bytes_%s, frag_slots_%s, %d, %d },"
                 % (s, s, len(data), len(resolved)))
    L.append("};")
    L.append("")
    for i, (role, _, _) in enumerate(ROLES):
        L.append("#define %s %d" % (role, i))
    L.append("#define FRAG_ROLE_COUNT %d" % len(ROLES))
    L.append("")
    L.append("static const unsigned char frag_role_shape[FRAG_ROLE_COUNT] = {")
    L.append("    " + ", ".join("FRAG_SHAPE_%s" % shape for (_, shape, _) in ROLES))
    L.append("};")
    L.append("static const unsigned char frag_role_vids[FRAG_ROLE_COUNT][FRAG_MAX_SLOTS] = {")
    for role, shape, vids in ROLES:
        n = len(shapes[shape_index[shape]][2])
        if n != len(vids):
            sys.exit("mkfrag: role %s: %d vids for a %d-slot shape" % (role, len(vids), n))
        padded = vids + ["0"] * (MAX_SLOTS - len(vids))
        L.append("    { " + ", ".join(padded) + " },   /* " + role + " */")
    L.append("};")
    L.append("")
    L.append("#endif /* BOARD_FRAGS_H */")

    tmp = outfile + ".tmp"
    with open(tmp, "w") as f:
        f.write("\n".join(L) + "\n")
    os.replace(tmp, outfile)
    if not dump:
        print("mkfrag: %s (%d shapes, %d roles)" % (outfile, len(shapes), len(ROLES)))


if __name__ == "__main__":
    main()
