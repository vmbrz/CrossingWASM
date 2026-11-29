#!/usr/bin/env python3
"""Copy runtime/src and retarget its Mario Kart Wii addresses to City Folk (RUUP01 rev 1).

The HLE runtime names each SDK function by MKW's address (PPC_NATIVE_OVERRIDE(801A8A50, ...),
REGISTER_NATIVE_FUNCTION(0x801A65F8, ...), direct calls to translated func_XXXXXXXX) and reads
MKW globals by address. This writes a copy for City Folk:
  * sdk_addresses.tsv  MKW function address -> City Folk address. Hooks whose function is "-"
    (not in City Folk), "?" (not mapped yet) or missing from the table are removed, so no hook
    ever lands on an unrelated City Folk function that happens to share an MKW address.
  * sdk_data.tsv       exact-text patches for data addresses and r13 offsets. A patch whose
    text is not found fails the run, so upstream changes cannot silently skip one.
The upstream tree is never modified. Usage:
  retarget_runtime.py <runtime/src> <out dir> --rel-layout <build/acwii/rel_layout.inc> [--report <file>]
"""
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# Every registration form the translator indexes (translator/.../GeneratedMarkers.cs).
HOOK = re.compile(r"\b(PPC_NATIVE_OVERRIDE(?:_VOID)?|REGISTER_NATIVE_FUNCTION(?:_AS)?|REGISTER_TRANSLATED_FUNCTION"
                  r"|GX_FATAL_STUB)\s*\(\s*(0x)?([0-9A-Fa-f]{8})\b")
# Symbols that carry an address in their name: translated functions and GX_FATAL_STUB's
# token-pasted gx_stub_<addr> (the stub macro and its hook must agree after the rewrite).
FUNC = re.compile(r"\b(func|gx_stub)_([0-9A-Fa-f]{8})\b")
LITERAL = re.compile(r"\b0x([0-9A-Fa-f]{8})(u?)\b")


def load_tsv(name):
    with open(os.path.join(HERE, name), encoding="utf-8") as f:
        return [l.rstrip("\n").split("\t") for l in f if l.strip() and not l.startswith("#")]


def same_case(src, hexdigits):
    return hexdigits.lower() if src == src.lower() else hexdigits.upper()


def statement_end(text, start):
    """Index just past the `;` that ends the macro statement opened at text[start]."""
    depth = 0
    i = text.index("(", start)
    while i < len(text):
        c = text[i]
        depth += c == "("
        depth -= c == ")"
        if depth == 0:
            j = i + 1
            while j < len(text) and text[j] in " \t":
                j += 1
            return j + 1 if j < len(text) and text[j] == ";" else i + 1
        i += 1
    raise ValueError(f"unbalanced macro at offset {start}")


def retarget(text, addrs, stats):
    out, pos = [], 0
    for m in HOOK.finditer(text):
        if m.start() < pos or text[:m.start()].rstrip().endswith("#define"):
            continue
        line_start = text.rfind("\n", 0, m.start()) + 1
        if text[line_start:m.start()].lstrip().startswith(("#define", "//")):
            continue
        mkw = m.group(3).lower()
        target = addrs.get(mkw, "?")
        out.append(text[pos:m.start(3)])
        if target not in ("-", "?"):
            out.append(same_case(m.group(3), target))
            pos = m.end(3)
            stats["hooks_mapped"] += 1
        else:
            end = statement_end(text, m.start())
            out.pop()
            out.append(text[pos:m.start()])
            why = "not in City Folk" if target == "-" else "no City Folk address yet"
            out.append(f"/* acwii: MKW hook 0x{mkw} removed ({why}) */")
            pos = end
            stats["hooks_removed"] += 1
    out.append(text[pos:])
    text = "".join(out)

    def sub_func(m):
        t = addrs.get(m.group(2).lower())
        if t in (None, "-", "?"):
            return m.group(0)
        stats["func_refs"] += 1
        return m.group(1) + "_" + same_case(m.group(2), t)

    def sub_literal(m):
        t = addrs.get(m.group(1).lower())
        if t in (None, "-", "?"):
            return m.group(0)
        stats["literals"] += 1
        return "0x" + same_case(m.group(1), t) + m.group(2)

    return LITERAL.sub(sub_literal, FUNC.sub(sub_func, text))


def sync_tree(staging, final):
    """Make `final` match `staging`, touching only files whose bytes differ. The folder itself is
    kept (on Windows a shell sitting in it keeps it locked)."""
    os.makedirs(final, exist_ok=True)
    wanted = set()
    for root, _, files in os.walk(staging):
        rel_root = os.path.relpath(root, staging)
        os.makedirs(os.path.join(final, rel_root), exist_ok=True)
        for name in files:
            rel = os.path.normpath(os.path.join(rel_root, name))
            wanted.add(rel)
            src, dst = os.path.join(staging, rel), os.path.join(final, rel)
            data = open(src, "rb").read()
            if not os.path.isfile(dst) or open(dst, "rb").read() != data:
                with open(dst, "wb") as f:
                    f.write(data)
    for root, dirs, files in os.walk(final, topdown=False):
        for name in files:
            rel = os.path.normpath(os.path.relpath(os.path.join(root, name), final))
            if rel not in wanted:
                os.remove(os.path.join(root, name))
        if root != final and not os.listdir(root):
            os.rmdir(root)


def main():
    args = sys.argv[1:]
    report = rel_layout = None
    for flag in ("--report", "--rel-layout"):
        if flag in args:
            i = args.index(flag)
            if flag == "--report":
                report = args[i + 1]
            else:
                rel_layout = args[i + 1]
            del args[i:i + 2]
    if len(args) != 2:
        sys.exit(__doc__)
    src, dst = args

    addrs = {row[0].lower(): row[1].lower() for row in load_tsv("sdk_addresses.tsv")}
    patches = {}
    for row in load_tsv("sdk_data.tsv"):
        patches.setdefault(row[0], []).append((row[1], row[2]))

    stats = {"hooks_mapped": 0, "hooks_removed": 0, "func_refs": 0, "literals": 0, "patches": 0}
    removed = []
    # runtime/src -> <dst>, and runtime/include -> <dst>/../runtime-include (patch keys "include/...").
    trees = [(src, dst, ""), (os.path.join(os.path.dirname(os.path.abspath(src)), "include"),
                              os.path.join(os.path.dirname(os.path.abspath(dst)), "runtime-include"), "include/")]
    # Everything is written to a staging copy first and then synced into dst, so files whose
    # content did not change keep their timestamps and an incremental build stays incremental.
    finals = {}
    for i, (tree_src, final, prefix) in enumerate(trees):
        tree_dst = final + ".staging"
        finals[tree_dst] = final
        trees[i] = (tree_src, tree_dst, prefix)
    for tree_src, tree_dst, prefix in trees:
        if os.path.isdir(tree_dst):
            shutil.rmtree(tree_dst)
        shutil.copytree(tree_src, tree_dst)
        for root, _, files in os.walk(tree_dst):
            for name in files:
                if not name.endswith((".cpp", ".h", ".inc", ".hpp")):
                    continue
                path = os.path.join(root, name)
                rel = prefix + os.path.relpath(path, tree_dst).replace(os.sep, "/")
                with open(path, encoding="utf-8", errors="surrogateescape", newline="") as f:
                    text = f.read()
                new = text
                for old, repl in patches.pop(rel, []):
                    if old not in new:
                        sys.exit(f"retarget: patch text not found in {rel}: {old!r}")
                    new = new.replace(old, repl)
                    stats["patches"] += 1
                before = stats["hooks_removed"]
                new = retarget(new, addrs, stats)
                if stats["hooks_removed"] != before:
                    removed.append(f"{rel}: {stats['hooks_removed'] - before}")
                if new != text:
                    with open(path, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
                        f.write(new)
    if patches:
        sys.exit(f"retarget: patches name files that do not exist: {sorted(patches)}")

    # City Folk-only sources (already at City Folk addresses, so copied after the rewrite) and the
    # REL layout table link_rels.py generated from the user's disc.
    overlay = os.path.join(HERE, "runtime-overlay")
    if os.path.isdir(overlay):
        if not rel_layout or not os.path.isfile(rel_layout):
            sys.exit("retarget: --rel-layout <build/acwii/rel_layout.inc> is required (run link_rels.py)")
        shutil.copytree(overlay, trees[0][1], dirs_exist_ok=True)
        shutil.copyfile(rel_layout, os.path.join(trees[0][1], "hle", "os", "acwii_rel_layout.inc"))

    for staging, final in finals.items():
        sync_tree(staging, final)
        shutil.rmtree(staging)

    summary = ", ".join(f"{k}={v}" for k, v in stats.items())
    print(f"retargeted {src} -> {dst}: {summary}")
    if report:
        with open(report, "w", encoding="utf-8", newline="\n") as f:
            f.write(summary + "\nremoved hooks per file:\n" + "\n".join(removed) + "\n")


if __name__ == "__main__":
    main()
