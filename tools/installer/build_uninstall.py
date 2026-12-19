"""Build the NSIS uninstaller's fixed file list using Python 3 on Windows.

Use the same native MSI file comparison as the uninstaller. This reads files
without installing or registering anything. The output is an NSIS !tempfile.
"""
import ctypes
from pathlib import Path
import sys


def file_hash(path):
    # MSIFILEHASHINFO starts with its size followed by four 32-bit values.
    info = (ctypes.c_uint32 * 5)(20)
    result = ctypes.windll.msi.MsiGetFileHashW(str(path.resolve(strict=True)), 0, info)
    if result:
        raise OSError(result, f"Cannot get MSI file hash of {path}")
    return "".join(f"{value:08X}" for value in info[1:])


def generate(output, files):
    directories = set()
    with Path(output).open("w", encoding="utf-8") as script:
        for source, relative in sorted(files):
            if relative.anchor or ".." in relative.parts or "$" in str(relative):
                raise ValueError(f"Unsupported package path {relative}")
            directories.update(relative.parents)
            print(f'StrCpy $0 "$INSTDIR\\{relative}"', file=script)
            print(f'StrCpy $1 "{file_hash(source)}"', file=script)
            print("Call un.RemoveUnchanged", file=script)
        for directory in sorted(directories, reverse=True):
            if directory.parts:
                print(f'RMDir "$INSTDIR\\{directory}"', file=script)


def files(client, launcher):
    root = Path("../..")
    yield Path(client), Path("openvchat-client.exe")
    yield Path(launcher), Path("OpenVChat-Setup-Assets.cmd")
    for name in ("LICENSE", "LICENSE-ADDENDUM.md", "NOTICE", "README.md",
                 "tools/vchat_setup_gui.py", "tools/vchat_studio.pyw", "tools/ws_irc_gateway.py"):
        yield root / name, Path(name)
    yield root / "client/README.md", Path("CLIENT-README.md")
    yield root / "docs/studio.md", Path("STUDIO.md")
    yield root / "docs/classic-controls.md", Path("docs/classic-controls.md")
    for name in ("OpenVChat-Studio.exe", "OpenVChat-Assets.exe", "Try Moon Hall.cmd"):
        yield root / "build/studio" / name, Path(name)
    for mask in ("*.dll", "OpenSSL-LICENSE.txt"):
        for p in (root / "build/client/Release").glob(mask):
            yield p, Path(p.name)
    for package in ("python/vchatfmt", "python/openvchat_avatar_server"):
        for p in (root / package).glob("*.py"):
            yield p, p.relative_to(root)
    studio = root / "build/studio"
    for p in (studio / "Demo").rglob("*"):
        if p.is_file():
            yield p, p.relative_to(studio)


if __name__ == "__main__":
    _, output, client_exe, asset_launcher = sys.argv
    generate(output, files(client_exe, asset_launcher))
