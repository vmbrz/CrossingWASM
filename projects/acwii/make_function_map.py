#!/usr/bin/env python3
"""Build a function_map (MAP.txt: "hexaddr name" per line) for a DOL that ships without symbols.

The translator only follows direct `bl` calls from the entry point, so functions reached through
vtables, callback tables or function pointers built in code are never discovered. This scans:
  1. every 32-bit word in the DOL's data sections that points at an instruction in a text section
     (vtables, callback tables, thread entry points), and
  2. `lis rX,hi` + `addi/ori rY,rX,lo` pairs in text that build a text address (callbacks passed as
     arguments).
Switch jump-table entries and any address not preceded by the end of a function are dropped,
because seeding a boundary in the middle of a function would silently split it.

The output is derived from the user's own disc, so it is written to the build tree and never
committed. Usage: make_function_map.py <main.dol> <out MAP.txt> [rel_layout.json]
With rel_layout.json (link_rels.py), main.dol is main_rels.dol and the linked modules are scanned too.
"""
import json
import struct
import sys

JUMP_TABLE_REACH = 0x8000  # jump-table targets lie within this many bytes of their bctr


def load_dol(path):
    d = open(path, "rb").read()
    off = struct.unpack(">18I", d[0:72])
    addr = struct.unpack(">18I", d[72:144])
    size = struct.unpack(">18I", d[144:216])
    entry = struct.unpack(">I", d[224:228])[0]
    text = [(addr[i], d[off[i]:off[i] + size[i]]) for i in range(7) if size[i]]
    data = [(addr[i], d[off[i]:off[i] + size[i]]) for i in range(7, 18) if size[i]]
    return entry, text, data


def words(base, blob):
    for i in range(0, len(blob) - 3, 4):
        yield base + i, struct.unpack_from(">I", blob, i)[0]


def find_jump_table_entries(text, data, code):
    """Data addresses of switch jump-table entries.

    Metrowerks lowers a switch to `lis rB,hi; addi rB,rB,lo; ... lwzx rT,rB,rI; mtctr rT; bctr`;
    the lwzx is required, since the same shape without it is a tail call through a table.
    The table starts at hi:lo and its entries point into the dispatching function, so they are
    collected until the first word that is not a code address near the `bctr`.
    """
    data_words = {}
    for base, blob in data:
        for a, w in words(base, blob):
            data_words[a] = w
    entries = set()
    for base, blob in text:
        ws = list(words(base, blob))
        for i, (bctr_at, w) in enumerate(ws):
            if w != 0x4E800420 or i < 2 or ws[i - 1][1] & 0xFC1FFFFF != 0x7C0903A6:  # mtctr; bctr
                continue
            window = [x for _, x in ws[max(0, i - 12):i]]
            # A switch indexes its table (lwzx); without one, lis/addi + mtctr/bctr is a tail call
            # through a vtable or function table, whose entries are real function starts.
            if not any(x >> 26 == 31 and (x >> 1) & 0x3FF == 23 for x in window):
                continue
            hi = {}
            table = None
            for x in window:
                op, rt, ra, imm = x >> 26, (x >> 21) & 31, (x >> 16) & 31, x & 0xFFFF
                if op == 15 and ra == 0:
                    hi[rt] = imm << 16
                elif op == 14 and ra in hi:
                    table = (hi[ra] + (imm - 0x10000 if imm & 0x8000 else imm)) & 0xFFFFFFFF
            a = table
            while a is not None and abs(data_words.get(a, 0) - bctr_at) < JUMP_TABLE_REACH and \
                    data_words.get(a, 0) in code:
                entries.add(a)
                a += 4
    return entries


def rel_entry_points(layout_path):
    """Module prolog/epilog/unresolved (link_rels.py layout): only reachable through the header.
    The linked code and data are already ordinary text/data sections of main_rels.dol."""
    modules = json.load(open(layout_path))["modules"]
    return {m[k] for m in modules for k in ("prolog", "epilog", "unresolved") if m[k]}


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    entry, text, data = load_dol(sys.argv[1])
    rel_seeds = rel_entry_points(sys.argv[3]) if len(sys.argv) == 4 else set()
    code = {}
    for base, blob in text:
        for a, w in words(base, blob):
            code[a] = w

    def reaches_terminator(a):
        # Real code reaches blr/bctr/rfi/b before any zero word or the section end. Tables kept in
        # .init (_rom_copy_info, _bss_init_info) and strings like the Metrowerks banner do not.
        for _ in range(0x4000):
            w = code.get(a)
            if w is None or w == 0:
                return False
            if w in (0x4E800020, 0x4E800420, 0x4C000064) or (w >> 26 == 18 and not w & 1):
                return True
            a += 4
        return False

    starts = {}

    def after_function_end(a):
        # A real start follows the previous function's last instruction (or padding / a section
        # start). Anything else is a mid-function address that happens to look like a pointer, and
        # seeding it would silently split a function in two.
        prev = code.get(a - 4)
        return prev is None or prev == 0 or prev in (0x4E800020, 0x4E800420, 0x4C000064) or (
            prev >> 26 == 18 and not prev & 1)

    def is_code_start(a):
        if a not in starts:
            starts[a] = code.get(a, 0) != 0 and after_function_end(a) and reaches_terminator(a)
        return starts[a]

    found = {entry} | rel_seeds
    jump_entries = find_jump_table_entries(text, data, code)

    # 1. Data-section pointers, except jump-table entries (their targets are inside a function).
    for base, blob in data:
        for a, w in words(base, blob):
            if a not in jump_entries and w & 3 == 0 and is_code_start(w):
                found.add(w)

    # 2. Direct `bl` targets. The translator follows calls too, but without a boundary here it can
    #    fold a callee that sits right after its caller's block into that block (NANDCheck did).
    for base, blob in text:
        for a, w in words(base, blob):
            if w >> 26 == 18 and w & 3 == 1:  # bl (relative, LK=1)
                t = w & 0x3FFFFFC
                t = (a + (t - 0x4000000 if t & 0x2000000 else t)) & 0xFFFFFFFF
                if is_code_start(t):
                    found.add(t)

    # 3. lis/addi and lis/ori address construction inside code.
    for base, blob in text:
        hi = {}
        for a, w in words(base, blob):
            op, rt, ra, imm = w >> 26, (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF
            if op == 15 and ra == 0:  # lis rT, imm
                hi[rt] = imm << 16
                continue
            target = None
            if op == 14 and ra in hi:  # addi rT, rA, simm
                target = (hi[ra] + (imm - 0x10000 if imm & 0x8000 else imm)) & 0xFFFFFFFF
            elif op == 24 and rt in hi:  # ori rA, rS, uimm (rS in the rt field)
                target = hi[rt] | imm
            if target is not None and target & 3 == 0 and is_code_start(target):
                found.add(target)
            if op in (16, 18, 19):  # any branch or call: register contents are no longer known
                hi.clear()

    with open(sys.argv[2], "w", newline="\n") as f:
        for a in sorted(found):
            f.write(f"{a:08x} fn_{a:08x}\n")
    print(f"{len(found)} function starts -> {sys.argv[2]}")


if __name__ == "__main__":
    main()
