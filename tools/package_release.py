#!/usr/bin/env python3
"""Package OpenVChat portable release archives (Windows, Linux, macOS, WebAssembly).

Always preserves LICENSE, LICENSE-ADDENDUM.md, and NOTICE (required by the
Apache-2.0 license and OpenVChat AI Attribution Addendum) and the notices of the
software inside, and never includes any of V-Chat's own files. Refuses a program
that would not start on a computer with nothing else installed.

With --stage, the folder in the zip is also written to disk, for the Windows
installer: tools/installer/openvchat.nsi installs that folder.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import posixpath
import re
import struct
import sys
import tempfile
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
ON_GITHUB = "https://github.com/CodaLilitari/OpenVChat/{}/main/{}"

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


class Folder:
    """What is in a package: a name for each file, what it holds, and whether it can be started."""

    def __init__(self) -> None:
        self.files: dict[str, tuple[bytes, bool]] = {}

    def add(self, name: str, content: Path | str | bytes, program: bool = False) -> None:
        if isinstance(content, Path):
            if not content.is_file():
                raise FileNotFoundError(f"missing release file: {content}")
            content = content.read_bytes()
        self.files[name] = (content.encode("utf-8") if isinstance(content, str) else content, program)

    def add_guides(self, guides: list[tuple[str, str]]) -> None:
        """Texts, with links that lead to what is in the package, and to GitHub for the rest."""
        here = dict(guides)

        def link(found: re.Match) -> str:
            target = posixpath.normpath(posixpath.join(posixpath.dirname(source), found[1]))
            there = ON_GITHUB.format("raw" if target.endswith(".png") else "blob", target)
            return f"]({here.get(target, there)}{found[2] or ''})"

        for source, name in guides:
            self.add(name, REPO_ROOT / source)
            if name.endswith(".md") and "/" not in name:
                text = self.files[name][0].decode("utf-8")
                self.add(name, re.sub(r"\]\((?!\w+:|#)([^)#\s]+)(#[^)\s]*)?\)", link, text))

    def write_zip(self, root: str, out_zip: Path) -> None:
        out_zip.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
            for name, (content, program) in self.files.items():
                info = zipfile.ZipInfo(f"{root}/{name}")
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = (0o100000 | (0o755 if program else 0o644)) << 16
                zf.writestr(info, content)

    def write_stage(self, folder: Path) -> None:
        """The same on disk, and beside it a list for the uninstaller, which takes away only what
        is still as it was installed. MD5 is what Windows' MsiGetFileHash reckons."""
        remove = ["; Written by tools/package_release.py."]
        folders = set()
        for name, (content, _) in sorted(self.files.items()):
            path = folder / name
            if not content or not re.fullmatch(r"[\w .()/-]+", name, re.ASCII) or ".." in name:
                raise ValueError(f"the uninstaller could not remove {name}")
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
            folders.update(p.as_posix() for p in Path(name).parents if p.name)
            md5 = "".join(f"{n:08X}" for n in struct.unpack("<4I", hashlib.md5(content).digest()))
            windows = name.replace("/", "\\")
            remove += [f'StrCpy $0 "$INSTDIR\\{windows}"', f'StrCpy $1 "{md5}"', "Call un.RemoveUnchanged"]
        for name in sorted(folders, reverse=True):
            windows = name.replace("/", "\\")
            remove.append(f'RMDir "$INSTDIR\\{windows}"')
        folder.with_name(folder.name + "-remove.nsh").write_text("\n".join(remove) + "\n", encoding="ascii")


def add_demo(package: Folder) -> None:
    """Studio's sample room and character, for people who have no V-Chat files yet."""
    sys.path.insert(0, str(REPO_ROOT / "python"))
    try:
        from vchatfmt import studio
    finally:
        sys.path.pop(0)
    with tempfile.TemporaryDirectory() as tmp:
        demo = Path(tmp)
        (demo / "Worlds").mkdir()
        studio.export_world(demo / "Worlds", studio.make_plan("Moon Hall", "Midnight", True, studio.START))
        for path in sorted(p for p in demo.rglob("*") if p.is_file()):
            package.add(f"Demo/{path.relative_to(demo).as_posix()}", path)
    package.add("Demo/Shared/Avatars/Lumen.png", studio.make_avatar(studio.CHARACTER_COLORS, "lantern")[0])


def package_desktop(platform_slug: str, binary: Path, out_zip: Path, studio: Path | None = None,
                    assets: Path | None = None, stage: Path | None = None) -> None:
    """studio and assets: the two tools as Windows programs of their own. Without them, and on
    other systems, they need the computer's Python."""
    missing = missing_elsewhere(platform_slug, binary)
    if missing:
        raise SystemExit(f"{binary.name} would not start everywhere, it needs: {', '.join(missing)}\n"
                         "Build it as .github/actions/client-package does.")
    package = Folder()
    package.add(binary.name, binary, program=True)
    package.add_guides([*LEGAL_AND_DOCS, ("docs/studio.md", "docs/studio.md"),
                        ("docs/classic-controls.md", "docs/classic-controls.md")])
    for name in ("vchat_studio.pyw", "vchat_setup_gui.py", "ws_irc_gateway.py"):
        package.add(f"tools/{name}", REPO_ROOT / "tools" / name, program=True)
    for name in ("vchatfmt", "openvchat_avatar_server"):
        for path in sorted((REPO_ROOT / "python" / name).glob("*.py")):
            package.add(f"python/{name}/{path.name}", path)
    add_demo(package)
    moon_hall = '--world "Moon Hall" --avatar Lumen.png --renderer classic --server ""'
    if platform_slug.startswith("windows"):
        for name, program, script in (("OpenVChat-Studio", studio, "vchat_studio.pyw"),
                                      ("OpenVChat-Assets", assets, "vchat_setup_gui.py")):
            if program:
                package.add(name + ".exe", program, program=True)
            else:
                package.add(name + ".cmd", f'@echo off\r\npy -3 "%~dp0tools\\{script}" %*\r\nif errorlevel 1 pause\r\n')
        if studio or assets:            # they contain the Python that this runs in, with what came with it
            package.add("PYTHON-LICENSE.txt", Path(sys.base_prefix) / "LICENSE.txt")
        start = '@echo off\r\nstart "" "%~dp0openvchat-client.exe"'
        package.add("OpenVChat Classic.cmd", f"{start} --renderer classic %*\r\n")
        package.add("Try Moon Hall.cmd", f'{start} --config "%LOCALAPPDATA%\\OpenVChat\\moon-hall.ini" '
                                         f'--vchat-root "%~dp0Demo" {moon_hall} %*\r\n')
    else:
        start = '#!/usr/bin/env bash\nDIR="$(cd "$(dirname "$0")" && pwd)"\nexec'
        package.add("openvchat-studio.sh", f'{start} python3 "$DIR/tools/vchat_studio.pyw" "$@"\n', program=True)
        package.add("openvchat-assets.sh", f'{start} python3 "$DIR/tools/vchat_setup_gui.py" "$@"\n', program=True)
        settings = ("Library/Application Support/OpenVChat" if platform_slug.startswith("macos") else ".config/openvchat")
        package.add("try-moon-hall.sh", f'{start} "$DIR/{binary.name}" --config "$HOME/{settings}/moon-hall.ini" '
                                        f'--vchat-root "$DIR/Demo" {moon_hall} "$@"\n', program=True)
    package.write_zip(f"openvchat-{platform_slug}", out_zip)
    if stage:
        package.write_stage(stage)


def package_web(web_dir: Path, out_zip: Path) -> None:
    package = Folder()
    for name in ("index.html", "index.js", "index.wasm"):
        package.add(f"www/{name}", web_dir / name)
    package.add("tools/ws_irc_gateway.py", REPO_ROOT / "tools/ws_irc_gateway.py", program=True)
    package.add_guides(LEGAL_AND_DOCS)
    package.write_zip("openvchat-web-wasm", out_zip)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Build OpenVChat portable zip package")
    ap.add_argument("--platform", required=True, help="Slug: windows-x64, linux-x64, macos-arm64, web-wasm")
    ap.add_argument("--binary", type=Path, help="Path to openvchat-client binary (desktop)")
    ap.add_argument("--studio", type=Path, help="Studio as a Windows program, made with PyInstaller")
    ap.add_argument("--assets", type=Path, help="Asset Setup as a Windows program, made with PyInstaller")
    ap.add_argument("--stage", type=Path, help="New folder to write the package's files to as well, for the installer")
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
        package_desktop(args.platform, args.binary, args.out, args.studio, args.assets, args.stage)

    size_kb = os.path.getsize(args.out) / 1024.0
    print(f"Packaged {args.out} ({size_kb:.1f} KiB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
