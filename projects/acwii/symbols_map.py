#!/usr/bin/env python3
r"""Build the translator function map from the City Folk PC port's RUUP01 symbol tables.

The port (rob646464/city-folk-recompiled) ships config/RUUP01/symbols.txt (main.dol) and
config/RUUP01/rels/<module>.txt (each REL, section-relative). Those are exact function starts and
names for this disc; the heuristic map (make_function_map.py) can split a function silently, which
mistranslates it. REL symbols are placed at the section homes link_rels.py chose.

Every file's SHA-1 must match the user's disc, so a different revision fails instead of mapping
wrong addresses.
Usage: symbols_map.py <port config\RUUP01 dir> <extracted disc root> <rel_layout.json> <out MAP.txt>
"""
import hashlib
import json
import os
import re
import sys

SYM = re.compile(r"^(\S+) = (\.\w+):0x([0-9A-Fa-f]+); // type:function")
HEAD = re.compile(r"sha1:([0-9a-f]{40})")
SECT = re.compile(r"(\.\w+):(\d+):0x[0-9A-Fa-f]+:[xdb]")


def sha1(path):
    return hashlib.sha1(open(path, "rb").read()).hexdigest()


def main():
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    cfg, disc, layout_path, out = sys.argv[1:]
    found = {}

    head = open(os.path.join(cfg, "symbols.txt"), encoding="utf-8").readline()
    want = HEAD.search(head).group(1)
    if sha1(os.path.join(disc, "sys", "main.dol")) != want:
        sys.exit("symbols_map: the port's symbols.txt is for a different main.dol")
    for line in open(os.path.join(cfg, "symbols.txt"), encoding="utf-8"):
        m = SYM.match(line)
        if m:
            found[int(m.group(3), 16)] = m.group(1)
    dol_count = len(found)

    homes = {m["name"]: {s["index"]: s["addr"] for s in m["sections"]}
             for m in json.load(open(layout_path))["modules"]}
    for name, home in homes.items():
        path = os.path.join(cfg, "rels", name[:-4] + ".txt")
        lines = open(path, encoding="utf-8").read().splitlines()
        if sha1(os.path.join(disc, "files", "rels", name)) != HEAD.search(lines[0]).group(1):
            sys.exit(f"symbols_map: {path} is for a different {name}")
        index = {n: int(i) for n, i in SECT.findall(lines[1])}
        for line in lines:
            m = SYM.match(line)
            if m:
                found[home[index[m.group(2)]] + int(m.group(3), 16)] = f"{name[:-6]}_{m.group(1)}"

    with open(out, "w", newline="\n") as f:
        for a in sorted(found):
            f.write(f"{a:08x} {found[a]}\n")
    print(f"{dol_count} main.dol + {len(found) - dol_count} REL function starts -> {out}")


if __name__ == "__main__":
    main()
