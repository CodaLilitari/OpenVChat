#!/usr/bin/env python3
"""Builds the V-Chat worlds add-on for Blender as an installable .zip.

It copies blender/vchat_worlds, vendors python/vchatfmt into it, adds the
licence files, and zips the result. In Blender 4.2 or later, install the zip
with Edit > Preferences > Get Extensions > Install from Disk.

Usage: tools/build_blender_addon.py [output folder]   (default: dist/)
Prints the path of the zip it wrote.
"""
import os
import re
import shutil
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = os.path.join(ROOT, "blender", "vchat_worlds")
LIBRARY = os.path.join(ROOT, "python", "vchatfmt")
EXTRAS = ("LICENSE", "LICENSE-ADDENDUM.md", "NOTICE")


def assemble(target):
    """Copies the add-on and its vendored library into target (a folder that will be the package)."""
    if os.path.exists(target):
        shutil.rmtree(target)
    ignore = shutil.ignore_patterns("__pycache__", "*.pyc")
    shutil.copytree(SOURCE, target, ignore=ignore)
    shutil.copytree(LIBRARY, os.path.join(target, "vchatfmt"), ignore=ignore)
    for name in EXTRAS:
        shutil.copy2(os.path.join(ROOT, name), os.path.join(target, name))
    return target


def version():
    with open(os.path.join(SOURCE, "blender_manifest.toml"), encoding="utf-8") as f:
        return re.search(r'^version\s*=\s*"([^"]+)"', f.read(), re.M).group(1)


def build(out_dir):
    os.makedirs(out_dir, exist_ok=True)
    path = os.path.join(out_dir, f"vchat_worlds-{version()}.zip")
    with tempfile.TemporaryDirectory() as tmp:
        folder = assemble(os.path.join(tmp, "vchat_worlds"))
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
            for base, _, files in os.walk(folder):
                for name in sorted(files):
                    full = os.path.join(base, name)
                    z.write(full, os.path.relpath(full, folder))
    return path


if __name__ == "__main__":
    print(build(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "dist")))
