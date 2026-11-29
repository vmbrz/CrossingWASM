#!/usr/bin/env python3
"""Assemble the City Folk CMake workspace without touching the upstream tree.

runtime/CMakeLists.txt finds its sources relative to itself (src/, include/, ../aurora-main,
../web, ../generated). This builds build/acwii/ws with the same shape: the real CMakeLists.txt,
City Folk's retargeted src/include (retarget_runtime.py), City Folk's generated/ tree, and
directory junctions to the unchanged upstream parts. Junctions need no admin rights.
Usage (from the webcompiled root): make_workspace.py
"""
import os
import shutil
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
B = os.path.join(ROOT, "build", "acwii")
WS = os.path.join(B, "ws")


def junction(link, target):
    if not os.path.isdir(target):
        sys.exit(f"make_workspace: missing {target}")
    if os.path.lexists(link):
        os.rmdir(link) if os.path.isdir(link) else os.remove(link)  # rmdir removes a junction, not its target
    if os.name == "nt":
        import _winapi
        _winapi.CreateJunction(target, link)
    else:
        os.symlink(target, link, target_is_directory=True)


def main():
    os.makedirs(os.path.join(WS, "runtime"), exist_ok=True)
    shutil.copyfile(os.path.join(ROOT, "runtime", "CMakeLists.txt"), os.path.join(WS, "runtime", "CMakeLists.txt"))
    for name in ("cmake", "assets", "third_party", "tests"):
        junction(os.path.join(WS, "runtime", name), os.path.join(ROOT, "runtime", name))
    junction(os.path.join(WS, "runtime", "src"), os.path.join(B, "runtime-src"))
    junction(os.path.join(WS, "runtime", "include"), os.path.join(B, "runtime-include"))
    for name in ("aurora-main", "web"):
        junction(os.path.join(WS, name), os.path.join(ROOT, name))
    junction(os.path.join(WS, "generated"), os.path.join(B, "generated"))
    print(f"workspace ready: {WS}")


if __name__ == "__main__":
    main()
