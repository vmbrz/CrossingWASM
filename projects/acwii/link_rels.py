#!/usr/bin/env python3
"""Statically link City Folk's REL modules at fixed addresses for translation.

City Folk loads 187 RELs at run time through OSLink/OSLinkFixed into heap buffers. A static
translation needs code at known addresses, so every section of every module gets a fixed home in
the guest memory overlay above MEM1 (0x81800000, which the game never uses): all code sections
packed into one region, then all data and BSS sections into another. Keeping code and data apart
matters: the translator treats address constants that point into a text section as possible
function pointers, so module data inside a text section would be decoded as code.

Every relocation is resolved against those homes, including imports from other modules (the
translator's own REL path only handles one REL and treats every import as "self"). The two regions
are appended to a copy of main.dol as one text and one data section, so the unchanged translator
sees the modules as ordinary code and data. At run time the OSLink HLE
(runtime-overlay/hle/os/os_link_acwii.cpp) copies each section of the game's freshly loaded buffer
to its home and applies the same relocations.

Outputs (all derived from the user's disc, never committed):
  <out>/main_rels.dol      main.dol + the linked modules
  <out>/rel_layout.json    per-section layout, used by make_function_map.py
  <out>/rel_layout.inc     C++ tables for the OSLink HLE
Usage: link_rels.py <extracted disc root> <out dir>
"""
import hashlib
import json
import os
import struct
import sys

MAIN_DOL_SHA256 = "c103fbb530aac06596fcab7fd92efd87441102407f4cfff90b407f45f16cc9fd"  # RUUP01 rev 1
OVERLAY_BASE = 0x81800000
OVERLAY_SIZE = 0x500000  # must match the memory.cpp patch in sdk_data.tsv
MIN_ALIGN = 32

R_PPC_ADDR32, R_PPC_ADDR16_LO, R_PPC_ADDR16_HA, R_PPC_REL24 = 1, 4, 6, 10
R_RVL_NONE, R_RVL_SECT, R_RVL_STOP = 201, 202, 203


def align(v, a):
    return (v + a - 1) & ~(a - 1)


class Rel:
    def __init__(self, name, data):
        self.name, self.data = name, data
        (self.id, _, _, nsec, secoff, _, _, self.version, self.bss_size, _, impoff, impsz) = \
            struct.unpack(">12I", data[:48])
        if self.version != 3:
            raise ValueError(f"{name}: REL version {self.version}, expected 3")
        self.prolog_sec, self.epilog_sec, self.unres_sec = data[48], data[49], data[50]
        self.prolog, self.epilog, self.unresolved = struct.unpack(">3I", data[52:64])
        self.align, self.bss_align = struct.unpack(">2I", data[64:72])
        self.sections = [struct.unpack(">2I", data[secoff + 8 * i:secoff + 8 * i + 8]) for i in range(nsec)]
        self.imports = [struct.unpack(">2I", data[impoff + 8 * i:impoff + 8 * i + 8]) for i in range(impsz // 8)]
        bss = [i for i, (off, size) in enumerate(self.sections) if off == 0 and size]
        if len(bss) > 1:
            raise ValueError(f"{name}: more than one BSS section")
        self.bss_index = bss[0] if bss else None
        self.home = [0] * nsec

    def kind(self, i):
        off, size = self.sections[i]
        if not size:
            return None
        if i == self.bss_index:
            return "bss"
        return "text" if off & 1 else "data"

    def section_addr(self, i):
        if not self.home[i]:
            raise ValueError(f"{self.name}: relocation against empty section {i}")
        return self.home[i]


def relocate(rel, mods, regions, branches):
    """Patch rel's sections (already copied into regions) at their homes; record every REL24."""
    for mod_id, reloff in rel.imports:
        src = None if mod_id == 0 else mods.get(mod_id)
        if mod_id and src is None:
            raise ValueError(f"{rel.name}: imports unknown module {mod_id}")
        cur, sec, offset = reloff, None, 0
        while True:
            delta, typ, ssec, addend = struct.unpack(">HBBI", rel.data[cur:cur + 8])
            cur += 8
            if typ == R_RVL_STOP:
                break
            if typ == R_RVL_SECT:
                sec, offset = ssec, 0
                continue
            offset += delta
            if typ == R_RVL_NONE:
                continue
            target = addend if mod_id == 0 else src.section_addr(ssec) + addend
            addr = rel.section_addr(sec) + offset
            blob, base = regions[rel.kind(sec)]
            site = addr - base
            if typ == R_PPC_ADDR32:
                struct.pack_into(">I", blob, site, target & 0xFFFFFFFF)
            elif typ == R_PPC_ADDR16_LO:
                struct.pack_into(">H", blob, site, target & 0xFFFF)
            elif typ == R_PPC_ADDR16_HA:
                struct.pack_into(">H", blob, site, ((target + 0x8000) >> 16) & 0xFFFF)
            elif typ == R_PPC_REL24:
                disp = (target - addr) & 0xFFFFFFFF
                if not (disp < 0x2000000 or disp >= 0xFE000000):
                    raise ValueError(f"{rel.name}: REL24 at {addr:08x} cannot reach {target:08x}")
                word = struct.unpack_from(">I", blob, site)[0]
                struct.pack_into(">I", blob, site, (word & 0xFC000003) | (disp & 0x03FFFFFC))
                branches.append((addr, target))
            else:
                raise ValueError(f"{rel.name}: unsupported relocation type {typ}")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    disc, out = sys.argv[1], sys.argv[2]
    dol = open(os.path.join(disc, "sys", "main.dol"), "rb").read()
    if hashlib.sha256(dol).hexdigest() != MAIN_DOL_SHA256:
        sys.exit("link_rels: main.dol is not RUUP01 revision 1")

    rel_dir = os.path.join(disc, "files", "rels")
    rels = sorted((Rel(n, open(os.path.join(rel_dir, n), "rb").read())
                   for n in os.listdir(rel_dir) if n.endswith(".rel")), key=lambda r: r.id)
    mods = {r.id: r for r in rels}
    if len(mods) != len(rels):
        sys.exit("link_rels: duplicate module ids")

    # Homes: every code section first, then every data/BSS section.
    cursor = OVERLAY_BASE
    for r in rels:
        for i in range(len(r.sections)):
            if r.kind(i) == "text":
                r.home[i] = cursor = align(cursor, max(r.align, MIN_ALIGN))
                cursor += r.sections[i][1]
    text_end = align(cursor, MIN_ALIGN)
    data_base = cursor = text_end
    for r in rels:
        for i in range(len(r.sections)):
            k = r.kind(i)
            if k in ("data", "bss"):
                r.home[i] = cursor = align(cursor, max(r.bss_align if k == "bss" else r.align, MIN_ALIGN))
                cursor += r.sections[i][1]
    data_end = align(cursor, MIN_ALIGN)
    if data_end > OVERLAY_BASE + OVERLAY_SIZE:
        sys.exit(f"link_rels: modules need {data_end - OVERLAY_BASE:#x} bytes, overlay holds {OVERLAY_SIZE:#x}")

    text_blob = bytearray(text_end - OVERLAY_BASE)
    data_blob = bytearray(data_end - data_base)
    regions = {"text": (text_blob, OVERLAY_BASE), "data": (data_blob, data_base), "bss": (data_blob, data_base)}
    for r in rels:
        for i, (off, size) in enumerate(r.sections):
            if r.kind(i) in ("text", "data"):
                blob, base = regions[r.kind(i)]
                blob[r.home[i] - base:r.home[i] - base + size] = r.data[off & ~1:(off & ~1) + size]
    branches = []
    for r in rels:
        relocate(r, mods, regions, branches)

    # Self-check: every resolved call/branch must land in executable code (a main.dol text section
    # or a module code section). A wrong section home fails here, not at run time.
    d_addr = struct.unpack(">18I", dol[72:144])
    d_size = struct.unpack(">18I", dol[144:216])
    code = [(d_addr[i], d_addr[i] + d_size[i]) for i in range(7) if d_size[i]]
    code += [(r.home[i], r.home[i] + r.sections[i][1]) for r in rels for i in range(len(r.sections))
             if r.kind(i) == "text"]
    bad = [(a, t) for a, t in branches if not any(lo <= t < hi for lo, hi in code)]
    if bad:
        sys.exit(f"link_rels: {len(bad)} branches land outside code, first {bad[0][0]:08x} -> {bad[0][1]:08x}")

    # main.dol uses text sections 0-1 and data sections 7-14; add one of each.
    hdr = bytearray(dol[:0x100])
    offs = list(struct.unpack(">18I", hdr[0:72]))
    addrs = list(struct.unpack(">18I", hdr[72:144]))
    sizes = list(struct.unpack(">18I", hdr[144:216]))
    t_slot = next(i for i in range(7) if sizes[i] == 0)
    d_slot = next(i for i in range(7, 18) if sizes[i] == 0)
    body = bytearray(dol[0x100:])
    for slot, addr, blob in ((t_slot, OVERLAY_BASE, text_blob), (d_slot, data_base, data_blob)):
        body += bytes(align(0x100 + len(body), 0x100) - 0x100 - len(body))
        offs[slot], addrs[slot], sizes[slot] = 0x100 + len(body), addr, len(blob)
        body += blob
    hdr[0:216] = struct.pack(">54I", *offs, *addrs, *sizes)

    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, "main_rels.dol"), "wb") as f:
        f.write(bytes(hdr) + bytes(body))

    layout = []
    for r in rels:
        secs = [{"index": i, "addr": r.home[i], "size": r.sections[i][1], "kind": r.kind(i)}
                for i in range(len(r.sections)) if r.kind(i)]
        entry = lambda s, o: r.home[s] + o if s else 0
        layout.append({"id": r.id, "name": r.name, "sections": secs,
                       "prolog": entry(r.prolog_sec, r.prolog), "epilog": entry(r.epilog_sec, r.epilog),
                       "unresolved": entry(r.unres_sec, r.unresolved),
                       "sha256": hashlib.sha256(r.data).hexdigest()})
    with open(os.path.join(out, "rel_layout.json"), "w", newline="\n") as f:
        json.dump({"text_base": OVERLAY_BASE, "text_end": text_end, "data_base": data_base,
                   "data_end": data_end, "modules": layout}, f, indent=1)

    with open(os.path.join(out, "rel_layout.inc"), "w", newline="\n") as f:
        f.write("// Generated by projects/acwii/link_rels.py from the user's disc. Do not edit.\n")
        f.write("// Section homes, one row per section index of each module (0 = empty section).\n")
        f.write("static constexpr uint32_t kAcRelSectionHomes[] = {\n")
        first = []
        n = 0
        for r in rels:
            first.append(n)
            f.write("    " + ", ".join(f"0x{h:08X}u" for h in r.home) + f",  // {r.name}\n")
            n += len(r.home)
        f.write("};\n// {module id, first row in kAcRelSectionHomes, section count}\n")
        f.write("static constexpr AcRelModule kAcRelModules[] = {\n")
        for r, k in zip(rels, first):
            f.write(f"    {{{r.id}u, {k}u, {len(r.home)}u}},\n")
        f.write("};\n")
    print(f"linked {len(rels)} modules: code {OVERLAY_BASE:08x}-{text_end:08x}, "
          f"data+bss {data_base:08x}-{data_end:08x} ({data_end - OVERLAY_BASE:#x} bytes)")


if __name__ == "__main__":
    main()
