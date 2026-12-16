#!/usr/bin/env python3
"""Package OpenVChat portable release archives (Windows, Linux, macOS, WebAssembly).

Always preserves LICENSE, LICENSE-ADDENDUM.md, and NOTICE (required by the
Apache-2.0 license and OpenVChat AI Attribution Addendum), and never includes
any Microsoft files.
"""

from __future__ import annotations

import argparse
import os
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]

LEGAL_AND_DOCS = [
    ("LICENSE", "LICENSE"),
    ("LICENSE-ADDENDUM.md", "LICENSE-ADDENDUM.md"),
    ("NOTICE", "NOTICE"),
    ("README.md", "README.md"),
    ("client/README.md", "CLIENT-README.md"),
]


def add_file(zf: zipfile.ZipFile, src: Path, arcname: str, executable: bool = False) -> None:
    if not src.is_file():
        raise FileNotFoundError(f"missing release file: {src}")
    info = zipfile.ZipInfo(arcname)
    info.compress_type = zipfile.ZIP_DEFLATED
    mode = 0o755 if executable else 0o644
    info.external_attr = (0o100000 | mode) << 16
    zf.writestr(info, src.read_bytes())


def package_desktop(platform_slug: str, binary: Path, out_zip: Path) -> None:
    root = f"openvchat-{platform_slug}"
    out_zip.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        add_file(zf, binary, f"{root}/{binary.name}", executable=True)
        for rel, dest in LEGAL_AND_DOCS:
            add_file(zf, REPO_ROOT / rel, f"{root}/{dest}")
        # Bundle companion gateway + open avatar server scripts
        add_file(zf, REPO_ROOT / "tools/ws_irc_gateway.py", f"{root}/tools/ws_irc_gateway.py", executable=True)
        for p in sorted((REPO_ROOT / "python/openvchat_avatar_server").glob("*.py")):
            add_file(zf, p, f"{root}/python/openvchat_avatar_server/{p.name}")
        if platform_slug.startswith("windows"):
            launcher = (
                "@echo off\r\n"
                "setlocal\r\n"
                "\"%~dp0openvchat-client.exe\" %*\r\n"
            ).encode("ascii")
            zf.writestr(f"{root}/OpenVChat.cmd", launcher)


def package_web(web_dir: Path, out_zip: Path) -> None:
    root = "openvchat-web-wasm"
    out_zip.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for fname in ("index.html", "index.js", "index.wasm"):
            add_file(zf, web_dir / fname, f"{root}/www/{fname}")
        add_file(zf, REPO_ROOT / "tools/ws_irc_gateway.py", f"{root}/tools/ws_irc_gateway.py", executable=True)
        for rel, dest in LEGAL_AND_DOCS:
            add_file(zf, REPO_ROOT / rel, f"{root}/{dest}")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Build OpenVChat portable zip package")
    ap.add_argument("--platform", required=True, help="Slug: windows-x64, linux-x64, macos-arm64, web-wasm")
    ap.add_argument("--binary", type=Path, help="Path to openvchat-client binary (desktop)")
    ap.add_argument("--web-dir", type=Path, help="Path to Emscripten output dir (web-wasm)")
    ap.add_argument("--out", required=True, type=Path, help="Output .zip path")
    args = ap.parse_args(argv)

    if args.platform == "web-wasm":
        if not args.web_dir:
            ap.error("--web-dir is required for web-wasm")
        package_web(args.web_dir, args.out)
    else:
        if not args.binary:
            ap.error("--binary is required for desktop platforms")
        package_desktop(args.platform, args.binary, args.out)

    size_kb = os.path.getsize(args.out) / 1024.0
    print(f"Packaged {args.out} ({size_kb:.1f} KiB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
