#!/usr/bin/env python3
"""Package OpenVChat portable release archives (Windows, Linux, macOS, WebAssembly).

Always preserves LICENSE, LICENSE-ADDENDUM.md, and NOTICE (required by the
Apache-2.0 license and OpenVChat AI Attribution Addendum) and the notices of the
software inside, and never includes any of V-Chat's own files. Refuses a program
that would not start on a computer with nothing else installed.
"""

from __future__ import annotations

import argparse
import os
import struct
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]

LEGAL_AND_DOCS = [
    ("LICENSE", "LICENSE"),
    ("LICENSE-ADDENDUM.md", "LICENSE-ADDENDUM.md"),
    ("NOTICE", "NOTICE"),
    ("THIRD-PARTY-NOTICES.txt", "THIRD-PARTY-NOTICES.txt"),
    ("README.md", "README.md"),
    ("client/README.md", "CLIENT-README.md"),
]

# What a program may ask of the computer it runs on: only what every computer of that kind has. Anything
# else has to be linked in, see .github/actions/client-package.
WINDOWS_DLLS = {
    "kernel32.dll", "user32.dll", "gdi32.dll", "winmm.dll", "imm32.dll", "ole32.dll", "oleaut32.dll",
    "version.dll", "advapi32.dll", "setupapi.dll", "shell32.dll", "ws2_32.dll", "crypt32.dll", "bcrypt.dll",
    "shlwapi.dll", "comdlg32.dll", "comctl32.dll", "cfgmgr32.dll", "rpcrt4.dll", "ntdll.dll",
}
LINUX_LIBRARIES = {
    "libc.so.6", "libm.so.6", "libdl.so.2", "libpthread.so.0", "librt.so.1", "ld-linux-x86-64.so.2",
}
LINUX_GLIBC = (2, 35)       # Ubuntu 22.04, Debian 12, Fedora 36 and newer
MAC_PLACES = ("/usr/lib/", "/System/Library/")


def _text(data: bytes, at: int) -> str:
    return data[at:data.index(b"\0", at)].decode("utf-8", "replace")


def _pe_imports(data: bytes) -> list[str]:
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    sections, optional = struct.unpack_from("<H", data, pe + 6)[0], struct.unpack_from("<H", data, pe + 20)[0]
    plus = struct.unpack_from("<H", data, pe + 24)[0] == 0x20B
    imports = struct.unpack_from("<I", data, pe + 24 + (112 if plus else 96) + 8)[0]
    table = [struct.unpack_from("<IIII", data, pe + 24 + optional + i * 40 + 8) for i in range(sections)]

    def offset(rva: int) -> int:
        for size, start, raw_size, raw in table:
            if start <= rva < start + max(size, raw_size):
                return raw + rva - start
        raise ValueError("address outside the program")

    out, at = [], offset(imports) if imports else len(data)
    while at + 20 <= len(data):
        name = struct.unpack_from("<I", data, at + 12)[0]
        if not name:
            break
        out.append(_text(data, offset(name)))
        at += 20
    return out


def _elf_imports(data: bytes) -> tuple[list[str], tuple[int, ...]]:
    """The libraries, and the newest GLIBC version asked for."""
    if data[4:6] != b"\x02\x01":
        raise ValueError("not a 64-bit little-endian program")
    table, size, count = struct.unpack_from("<Q", data, 32)[0], *struct.unpack_from("<HH", data, 54)
    segments = [struct.unpack_from("<IIQQQQ", data, table + i * size) for i in range(count)]

    def offset(address: int) -> int:
        for kind, _, start, vaddr, _, length in segments:
            if kind == 1 and vaddr <= address < vaddr + length:
                return start + address - vaddr
        raise ValueError("address outside the program")

    dynamic = next((s for s in segments if s[0] == 2), None)
    entries = []
    at = dynamic[2] if dynamic else len(data)
    while at + 16 <= len(data):
        tag, value = struct.unpack_from("<qQ", data, at)
        if not tag:
            break
        entries.append((tag, value))
        at += 16
    values = dict(entries)
    strings = offset(values[5]) if 5 in values else 0
    needed = [_text(data, strings + v) for tag, v in entries if tag == 1]
    newest = (0,)
    if 0x6FFFFFFE in values:                                    # what versions of them
        need = offset(values[0x6FFFFFFE])
        for _ in range(values[0x6FFFFFFF]):
            _, many, _, aux, following = struct.unpack_from("<HHIII", data, need)
            aux += need
            for _ in range(many):
                _, _, _, name, step = struct.unpack_from("<IHHII", data, aux)
                name = _text(data, strings + name)
                if name.startswith("GLIBC_2"):
                    newest = max(newest, tuple(int(n) for n in name[6:].split(".")))
                aux += step
            need += following
    return needed, newest


def _macho_imports(data: bytes) -> list[str]:
    count = struct.unpack_from("<I", data, 16)[0]
    out, at = [], 32
    for _ in range(count):
        command, size = struct.unpack_from("<II", data, at)
        if command & 0x7FFFFFFF in (0xC, 0x18, 0x1F, 0x23):     # load, weak, re-export, upward
            out.append(_text(data, at + struct.unpack_from("<I", data, at + 8)[0]))
        at += size
    return out


def missing_elsewhere(platform_slug: str, program: Path) -> list[str]:
    """What this program needs that a computer with nothing else installed does not have."""
    data = program.read_bytes()
    if platform_slug.startswith("windows"):
        if data[:2] != b"MZ":
            raise ValueError(f"{program} is not a Windows program")
        return [n for n in _pe_imports(data)
                if n.lower() not in WINDOWS_DLLS and not n.lower().startswith(("api-ms-win-", "ext-ms-win-"))]
    if platform_slug.startswith("linux"):
        if data[:4] != b"\x7fELF":
            raise ValueError(f"{program} is not a Linux program")
        needed, glibc = _elf_imports(data)
        newer = [f"glibc {'.'.join(map(str, glibc))} or newer"] if glibc > LINUX_GLIBC else []
        return [n for n in needed if n not in LINUX_LIBRARIES] + newer
    if platform_slug.startswith("macos"):
        if data[:4] != b"\xcf\xfa\xed\xfe":
            raise ValueError(f"{program} is not a 64-bit Mac program")
        return [n for n in _macho_imports(data) if not n.startswith(MAC_PLACES)]
    raise ValueError(f"unknown platform {platform_slug}")


def add_file(zf: zipfile.ZipFile, src: Path, arcname: str, executable: bool = False) -> None:
    if not src.is_file():
        raise FileNotFoundError(f"missing release file: {src}")
    info = zipfile.ZipInfo(arcname)
    info.compress_type = zipfile.ZIP_DEFLATED
    mode = 0o755 if executable else 0o644
    info.external_attr = (0o100000 | mode) << 16
    zf.writestr(info, src.read_bytes())


def package_desktop(platform_slug: str, binary: Path, out_zip: Path) -> None:
    missing = missing_elsewhere(platform_slug, binary)
    if missing:
        raise SystemExit(f"{binary.name} would not start everywhere, it needs: {', '.join(missing)}\n"
                         "Build it as .github/actions/client-package does.")
    root = f"openvchat-{platform_slug}"
    out_zip.parent.mkdir(parents=True, exist_ok=True)

    with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        add_file(zf, binary, f"{root}/{binary.name}", executable=True)
        for rel, dest in LEGAL_AND_DOCS:
            add_file(zf, REPO_ROOT / rel, f"{root}/{dest}")
        # Bundle companion setup GUI, vchatfmt, gateway, and open avatar server scripts
        add_file(zf, REPO_ROOT / "tools/vchat_setup_gui.py", f"{root}/tools/vchat_setup_gui.py", executable=True)
        add_file(zf, REPO_ROOT / "tools/ws_irc_gateway.py", f"{root}/tools/ws_irc_gateway.py", executable=True)
        for p in sorted((REPO_ROOT / "python/vchatfmt").glob("*.py")):
            add_file(zf, p, f"{root}/python/vchatfmt/{p.name}")
        for p in sorted((REPO_ROOT / "python/openvchat_avatar_server").glob("*.py")):
            add_file(zf, p, f"{root}/python/openvchat_avatar_server/{p.name}")
        if platform_slug.startswith("windows"):
            launcher = (
                "@echo off\r\n"
                "setlocal\r\n"
                "\"%~dp0openvchat-client.exe\" %*\r\n"
            ).encode("ascii")
            zf.writestr(f"{root}/OpenVChat.cmd", launcher)
            setup_launcher = (
                "@echo off\r\n"
                "setlocal\r\n"
                "where pythonw >nul 2>nul && (start \"\" pythonw \"%~dp0tools\\vchat_setup_gui.py\" %* & exit /b 0)\r\n"
                "where python >nul 2>nul && (python \"%~dp0tools\\vchat_setup_gui.py\" %* & exit /b %ERRORLEVEL%)\r\n"
                "where py >nul 2>nul && (py -3 \"%~dp0tools\\vchat_setup_gui.py\" %* & exit /b %ERRORLEVEL%)\r\n"
                "\"%~dp0openvchat-client.exe\" %*\r\n"
            ).encode("ascii")
            zf.writestr(f"{root}/OpenVChat-Setup-Assets.cmd", setup_launcher)
        else:
            setup_sh = (
                "#!/usr/bin/env bash\n"
                "DIR=\"$(cd \"$(dirname \"$0\")\" && pwd)\"\n"
                "exec python3 \"$DIR/tools/vchat_setup_gui.py\" \"$@\"\n"
            ).encode("ascii")
            info = zipfile.ZipInfo(f"{root}/openvchat-setup-assets.sh")
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (0o100000 | 0o755) << 16
            zf.writestr(info, setup_sh)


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
