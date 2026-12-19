#!/usr/bin/env python3
"""Package OpenVChat portable release archives (Windows, Linux, macOS, WebAssembly).

Always preserves LICENSE, LICENSE-ADDENDUM.md, and NOTICE (required by the
Apache-2.0 license and OpenVChat AI Attribution Addendum), and never includes
any Microsoft files.
"""

from __future__ import annotations

import argparse
import os
import shutil
import struct
import sys
import tempfile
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

# Standard Windows OS + VC++ 2015-2022 runtime DLLs provided by the OS/redist.
WINDOWS_SYSTEM_DLLS = {
    "kernel32.dll", "user32.dll", "gdi32.dll", "winmm.dll", "imm32.dll",
    "ole32.dll", "oleaut32.dll", "version.dll", "advapi32.dll", "setupapi.dll",
    "shell32.dll", "ws2_32.dll", "crypt32.dll", "bcrypt.dll", "shlwapi.dll",
    "comdlg32.dll", "comctl32.dll", "cfgmgr32.dll", "d3d12.dll", "dxgi.dll",
    "d3dcompiler_47.dll", "rpcrt4.dll", "secur32.dll", "ntdll.dll",
    "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll",
    "vcruntime140.dll", "vcruntime140_1.dll", "ucrtbase.dll",
}


def read_pe_imports(path: Path) -> list[str]:
    """Return DLL names imported by a Windows PE32/PE32+ binary."""
    data = path.read_bytes()
    if len(data) < 0x40 or data[:2] != b"MZ":
        return []
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if pe_off + 24 > len(data) or data[pe_off : pe_off + 4] != b"PE\x00\x00":
        return []
    num_sec = struct.unpack_from("<H", data, pe_off + 6)[0]
    opt_sz = struct.unpack_from("<H", data, pe_off + 20)[0]
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]
    dd_off = opt_off + (112 if magic == 0x20B else 96)
    imp_rva, _imp_sz = struct.unpack_from("<II", data, dd_off + 8)
    if imp_rva == 0:
        return []
    sec_off = opt_off + opt_sz
    sections = []
    for i in range(num_sec):
        s = sec_off + i * 40
        vsz, vrva, rsz, rptr = struct.unpack_from("<IIII", data, s + 8)
        sections.append((vrva, max(vsz, rsz), rptr))

    def rva_to_off(rva: int) -> int | None:
        for vrva, sz, rptr in sections:
            if vrva <= rva < vrva + sz:
                return rptr + (rva - vrva)
        return None

    off = rva_to_off(imp_rva)
    dlls: list[str] = []
    while off is not None and off + 20 <= len(data):
        _ilt, _ts, _fwd, name_rva, _iat = struct.unpack_from("<IIIII", data, off)
        if name_rva == 0:
            break
        noff = rva_to_off(name_rva)
        if noff is None:
            break
        end = data.index(b"\x00", noff)
        dlls.append(data[noff:end].decode("ascii", errors="replace"))
        off += 20
    return dlls


def is_windows_system_dll(name: str) -> bool:
    low = name.lower()
    return (
        low in WINDOWS_SYSTEM_DLLS
        or low.startswith("api-ms-win-")
        or low.startswith("ext-ms-win-")
    )


def find_windows_runtime_dlls(binary: Path) -> list[Path]:
    """Recursively locate all non-system DLLs imported by binary (e.g. OpenSSL)."""
    search_dirs: list[Path] = [binary.parent]
    for env_var in ("OPENSSL_ROOT_DIR", "OPENSSL_DIR"):
        val = os.environ.get(env_var)
        if val:
            search_dirs.append(Path(val) / "bin")
            search_dirs.append(Path(val))
    for fixed in (
        Path("C:/Program Files/OpenSSL/bin"),
        Path("C:/Program Files/OpenSSL-Win64/bin"),
        Path("C:/Strawberry/c/bin"),
    ):
        if fixed.is_dir():
            search_dirs.append(fixed)
    for entry in os.environ.get("PATH", "").split(os.pathsep):
        if entry:
            p = Path(entry)
            if p.is_dir():
                search_dirs.append(p)

    found: dict[str, Path] = {}
    queue: list[Path] = [binary]
    seen_bins: set[Path] = set()
    while queue:
        cur = queue.pop(0)
        if cur in seen_bins:
            continue
        seen_bins.add(cur)
        for dll_name in read_pe_imports(cur):
            if is_windows_system_dll(dll_name):
                continue
            key = dll_name.lower()
            if key in found:
                continue
            located: Path | None = None
            for d in search_dirs:
                cand = d / dll_name
                if cand.is_file():
                    located = cand
                    break
            if located is None:
                raise FileNotFoundError(
                    f"Required non-system DLL '{dll_name}' (imported by {cur.name}) "
                    f"not found beside binary or in PATH/OpenSSL directories"
                )
            found[key] = located
            queue.append(located)
    return [found[k] for k in sorted(found)]


def add_file(zf: zipfile.ZipFile, src: Path, arcname: str, executable: bool = False) -> None:
    if not src.is_file():
        raise FileNotFoundError(f"missing release file: {src}")
    info = zipfile.ZipInfo(arcname)
    info.compress_type = zipfile.ZIP_DEFLATED
    mode = 0o755 if executable else 0o644
    info.external_attr = (0o100000 | mode) << 16
    zf.writestr(info, src.read_bytes())


def add_demo(zf: zipfile.ZipFile, root: str) -> None:
    """Give new users a complete, editable offline world without any original assets."""
    sys.path.insert(0, str(REPO_ROOT / "python"))
    try:
        from vchatfmt import studio
    finally:
        sys.path.pop(0)
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder / "Worlds").mkdir()
        plan = studio.make_plan("Moon Hall", "Midnight", True, studio.START)
        studio.export_world(folder / "Worlds", plan)
        avatars = folder / "Shared/Avatars"
        avatars.mkdir(parents=True)
        png, _ = studio.make_avatar(studio.CHARACTER_COLORS, "lantern")
        studio.save_png(avatars / "Lumen.png", png)
        for path in sorted(folder.rglob("*")):
            if path.is_file():
                add_file(zf, path, f"{root}/Demo/{path.relative_to(folder).as_posix()}")


def package_desktop(platform_slug: str, binary: Path, out_zip: Path,
                    studio: Path | None = None, assets: Path | None = None) -> None:
    root = f"openvchat-{platform_slug}"
    out_zip.parent.mkdir(parents=True, exist_ok=True)
    bundled_dlls: list[Path] = []
    if platform_slug.startswith("windows"):
        bundled_dlls = find_windows_runtime_dlls(binary)
        # Also mirror beside binary so NSIS installer packages the exact same DLLs
        for dll in bundled_dlls:
            dest = binary.parent / dll.name
            if dest.resolve() != dll.resolve():
                shutil.copy2(dll, dest)
        if bundled_dlls:
            print("Bundling Windows runtime DLLs:", ", ".join(d.name for d in bundled_dlls))

    with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        add_file(zf, binary, f"{root}/{binary.name}", executable=True)
        for dll in bundled_dlls:
            add_file(zf, dll, f"{root}/{dll.name}", executable=True)
        if any(d.name.lower().startswith(("libssl", "libcrypto")) for d in bundled_dlls):
            add_file(zf, binary.parent / "OpenSSL-LICENSE.txt", f"{root}/OpenSSL-LICENSE.txt")
        for rel, dest in LEGAL_AND_DOCS:
            add_file(zf, REPO_ROOT / rel, f"{root}/{dest}")
        # Bundle companion setup GUI, vchatfmt, gateway, and open avatar server scripts
        add_file(zf, REPO_ROOT / "tools/vchat_setup_gui.py", f"{root}/tools/vchat_setup_gui.py", executable=True)
        add_file(zf, REPO_ROOT / "tools/vchat_studio.pyw", f"{root}/tools/vchat_studio.pyw", executable=True)
        add_file(zf, REPO_ROOT / "docs/studio.md", f"{root}/docs/studio.md")
        add_file(zf, REPO_ROOT / "docs/classic-controls.md", f"{root}/docs/classic-controls.md")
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
            add_demo(zf, root)
            zf.writestr(f"{root}/Try Moon Hall.cmd",
                        '@echo off\r\nstart "" "%~dp0openvchat-client.exe" --renderer classic '
                        '--width 884 --height 681 --config "%LOCALAPPDATA%\\OpenVChat\\moon-hall.ini" '
                        '--vchat-root "%~dp0Demo" --world "Moon Hall" --avatar Lumen.png --server ""\r\n')
            zf.writestr(f"{root}/OpenVChat Classic.cmd",
                        '@echo off\r\nstart "" "%~dp0openvchat-client.exe" --renderer classic --width 884 --height 681 %*\r\n')
            if studio:
                add_file(zf, studio, f"{root}/OpenVChat-Studio.exe", executable=True)
            else:
                zf.writestr(f"{root}/OpenVChat Studio.cmd",
                            '@echo off\r\npy -3 "%~dp0tools\\vchat_studio.pyw" %*\r\nif errorlevel 1 pause\r\n')
            setup_launcher = (
                "@echo off\r\n"
                "setlocal\r\n"
                "where pythonw >nul 2>nul && (start \"\" pythonw \"%~dp0tools\\vchat_setup_gui.py\" %* & exit /b 0)\r\n"
                "where python >nul 2>nul && (python \"%~dp0tools\\vchat_setup_gui.py\" %* & exit /b %ERRORLEVEL%)\r\n"
                "where py >nul 2>nul && (py -3 \"%~dp0tools\\vchat_setup_gui.py\" %* & exit /b %ERRORLEVEL%)\r\n"
                "\"%~dp0openvchat-client.exe\" %*\r\n"
            ).encode("ascii")
            if assets:
                add_file(zf, assets, f"{root}/OpenVChat-Assets.exe", executable=True)
                setup_launcher = b'@echo off\r\nstart "" "%~dp0OpenVChat-Assets.exe" %*\r\n'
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
            studio_launcher = zipfile.ZipInfo(f"{root}/openvchat-studio.sh")
            studio_launcher.external_attr = (0o100000 | 0o755) << 16
            zf.writestr(studio_launcher, setup_sh.replace(b"vchat_setup_gui.py", b"vchat_studio.pyw"))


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
    ap.add_argument("--studio", type=Path, help="Standalone Windows Studio executable")
    ap.add_argument("--assets", type=Path, help="Standalone Windows Asset Setup executable")
    ap.add_argument("--installer-stage", type=Path, help="Stage the exact packaged demo for NSIS")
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
        package_desktop(args.platform, args.binary, args.out, args.studio, args.assets)
        if args.installer_stage:
            prefix = f"openvchat-{args.platform}/"
            with zipfile.ZipFile(args.out) as z:
                for name in z.namelist():
                    if name.startswith(prefix + "Demo/") or name == prefix + "Try Moon Hall.cmd":
                        path = args.installer_stage / name[len(prefix):]
                        path.parent.mkdir(parents=True, exist_ok=True)
                        path.write_bytes(z.read(name))

    size_kb = os.path.getsize(args.out) / 1024.0
    print(f"Packaged {args.out} ({size_kb:.1f} KiB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
