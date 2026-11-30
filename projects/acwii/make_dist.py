#!/usr/bin/env python3
"""Assemble the CrossingWASM site (build/acwii/dist).

  * the page: projects/acwii/site plus the shared stylesheet web/site/style.css
  * the CMake build's WiiCompiled.js/.wasm, published as CrossingWASM.js/.wasm
  * the user's disc as hard links under disc/ (sys/ and files/; no extra space, never modified)
  * disc-manifest.json and products.json, then content-hashing and .gz/.br (web/tools)
Usage (from the webcompiled root): make_dist.py <extracted disc root>
       make_dist.py --site-only   (only re-copy the page files)
"""
import glob
import hashlib
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
DIST = os.path.join(ROOT, "build", "acwii", "dist")
PY = os.path.join(ROOT, "tools", "python", "python.exe") if os.name == "nt" else sys.executable
TITLE = "Animal Crossing: Let's Go to the City"


SITE_FILES_SHARED = ("style.css",)
STALE = ("touch.js", "acwii.css", "WiiCompiled.js", "WiiCompiled.wasm")


def copy_site():
    for name in SITE_FILES_SHARED:
        shutil.copyfile(os.path.join(ROOT, "web", "site", name), os.path.join(DIST, name))
    site = os.path.join(HERE, "site")
    for name in os.listdir(site):
        shutil.copyfile(os.path.join(site, name), os.path.join(DIST, name))
    # Content-stamped links, so a CDN or browser cache (e.g. a Cloudflare tunnel) never mixes a
    # new page with an old stylesheet or script.
    index = os.path.join(DIST, "index.html")
    with open(index, encoding="utf-8") as f:
        html = f.read()
    for name in ("style.css", "crossing.css", "main.js"):
        with open(os.path.join(DIST, name), "rb") as f:
            stamp = hashlib.sha256(f.read()).hexdigest()[:10]
        attr = "src" if name.endswith(".js") else "href"
        old = f'{attr}="{name}"'
        assert html.count(old) == 1, old
        html = html.replace(old, f'{attr}="{name}?v={stamp}"')
    with open(index, "w", encoding="utf-8", newline=chr(10)) as f:
        f.write(html)


def link_tree(src, dst):
    for root, _, files in os.walk(src):
        out = os.path.join(dst, os.path.relpath(root, src))
        os.makedirs(out, exist_ok=True)
        for f in files:
            try:
                os.link(os.path.join(root, f), os.path.join(out, f))
            except OSError:
                shutil.copyfile(os.path.join(root, f), os.path.join(out, f))


def main():
    if sys.argv[1:] == ["--site-only"]:  # just refresh the branded page files
        os.makedirs(DIST, exist_ok=True)
        copy_site()
        print(f"page files refreshed in {DIST}")
        return
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    disc = sys.argv[1]
    built = os.path.join(DIST, "WiiCompiled.wasm")
    if not os.path.isfile(built):
        sys.exit("make_dist: build/acwii/dist/WiiCompiled.wasm is missing (run build_wasm.ps1 -Build)")
    for old in glob.glob(os.path.join(DIST, "CrossingWASM.*.wasm*")) + glob.glob(os.path.join(DIST, "WiiCompiled.*.wasm*")):
        os.remove(old)
    os.replace(os.path.join(DIST, "WiiCompiled.js"), os.path.join(DIST, "CrossingWASM.js"))
    os.replace(built, os.path.join(DIST, "CrossingWASM.wasm"))
    for name in STALE:
        if os.path.exists(os.path.join(DIST, name)):
            os.remove(os.path.join(DIST, name))
    copy_site()
    if not os.path.isdir(os.path.join(DIST, "disc", "files")):
        for part in ("sys", "files"):
            link_tree(os.path.join(disc, part), os.path.join(DIST, "disc", part))
    subprocess.check_call([PY, "-I", os.path.join(ROOT, "web", "tools", "make_disc_manifest.py"),
                           os.path.join(DIST, "disc"), os.path.join(DIST, "disc-manifest.json")])
    with open(os.path.join(DIST, "products.json"), "w", encoding="utf-8", newline="\n") as f:
        f.write('[{"id":"CrossingWASM","title":"%s","glue":"CrossingWASM.js"}]\n' % TITLE)
    subprocess.check_call([PY, "-I", os.path.join(ROOT, "web", "tools", "precompress_dist.py"), DIST])
    print(f"site ready: {DIST}")


if __name__ == "__main__":
    main()
