#!/usr/bin/env python3
"""Check the OSLink HLE's algorithm against link_rels.py's static link, for every module.

Mirrors Link() in runtime-overlay/hle/os/os_link_acwii.cpp step by step on a fake guest memory:
each REL file is placed in a heap buffer, linked, and every section home must then hold exactly
the bytes link_rels.py put into main_rels.dol; the header's entry points must match the layout.
This tests the algorithm, not the C++ (no compiler in this environment).
Usage: test_os_link.py <extracted disc root> <build/acwii>
"""
import json
import os
import struct
import sys


class Mem:
    def __init__(self):
        self.pages = {}

    def _page(self, a):
        return self.pages.setdefault(a >> 16, bytearray(0x10000))

    def read(self, a, n):
        return bytes(self._page(a + i)[(a + i) & 0xFFFF] for i in range(n))

    def write(self, a, b):
        for i, x in enumerate(b):
            self._page(a + i)[(a + i) & 0xFFFF] = x

    r8 = lambda s, a: s.read(a, 1)[0]
    r16 = lambda s, a: struct.unpack(">H", s.read(a, 2))[0]
    r32 = lambda s, a: struct.unpack(">I", s.read(a, 4))[0]
    w16 = lambda s, a, v: s.write(a, struct.pack(">H", v & 0xFFFF))
    w32 = lambda s, a, v: s.write(a, struct.pack(">I", v & 0xFFFFFFFF))


def link(mem, info, homes):
    """Python mirror of Link() in os_link_acwii.cpp."""
    in_buf = lambda v: v if v >= 0x80000000 else info + v
    mid = mem.r32(info)
    me = homes[mid]
    nsec = mem.r32(info + 0x0C)
    assert nsec == len(me)
    secs = in_buf(mem.r32(info + 0x10))
    for i in range(nsec):
        off, size = mem.r32(secs + 8 * i), mem.r32(secs + 8 * i + 4)
        if size and me[i]:
            mem.write(me[i], bytes(size) if off == 0 else mem.read(in_buf(off & ~1), size))
    imp = in_buf(mem.r32(info + 0x28))
    for e in range(imp, imp + mem.r32(info + 0x2C), 8):
        other = mem.r32(e)
        cur, site = in_buf(mem.r32(e + 4)), 0
        while True:
            delta, typ, ssec, add = mem.r16(cur), mem.r8(cur + 2), mem.r8(cur + 3), mem.r32(cur + 4)
            cur += 8
            if typ == 203:
                break
            if typ == 202:
                site = me[ssec]
                continue
            site += delta
            if typ == 201:
                continue
            t = homes[other][ssec] + add if other else add
            if typ == 1:
                mem.w32(site, t)
            elif typ == 4:
                mem.w16(site, t)
            elif typ == 6:
                mem.w16(site, (t + 0x8000) >> 16)
            elif typ == 10:
                mem.w32(site, (mem.r32(site) & 0xFC000003) | ((t - site) & 0x03FFFFFC))
            else:
                raise AssertionError(f"type {typ}")
    for sf, vf in ((0x30, 0x34), (0x31, 0x38), (0x32, 0x3C)):
        s, v = mem.r8(info + sf), mem.r32(info + vf)
        if s and v < 0x80000000:
            mem.w32(info + vf, me[s] + v)


def main():
    disc, build = sys.argv[1], sys.argv[2]
    layout = json.load(open(os.path.join(build, "rel_layout.json")))
    dol = open(os.path.join(build, "main_rels.dol"), "rb").read()
    off, addr, size = (struct.unpack(">18I", dol[o:o + 72]) for o in (0, 72, 144))

    def linked(a, n):
        for i in range(18):
            if size[i] and addr[i] <= a < addr[i] + size[i]:
                return dol[off[i] + a - addr[i]:off[i] + a - addr[i] + n]
        raise AssertionError(f"{a:08x} not in main_rels.dol")

    homes = {}
    for m in layout["modules"]:
        n = struct.unpack(">I", open(os.path.join(disc, "files", "rels", m["name"]), "rb").read()[12:16])[0]
        homes[m["id"]] = [0] * n
        for s in m["sections"]:
            homes[m["id"]][s["index"]] = s["addr"]

    mem = Mem()
    info = 0x80900000  # any heap buffer: the link must not depend on where the game loaded it
    for m in layout["modules"]:
        data = open(os.path.join(disc, "files", "rels", m["name"]), "rb").read()
        mem.write(info, data)
        link(mem, info, homes)
        for s in m["sections"]:
            assert mem.read(s["addr"], s["size"]) == linked(s["addr"], s["size"]), (m["name"], s)
        for k, field in (("prolog", 0x34), ("epilog", 0x38), ("unresolved", 0x3C)):
            assert not m[k] or mem.r32(info + field) == m[k], (m["name"], k)
        info += (len(data) + 0x1F) & ~0x1F
    print(f"OSLink mirror matches link_rels.py for all {len(layout['modules'])} modules")


if __name__ == "__main__":
    main()
