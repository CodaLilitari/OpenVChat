"""The packager refuses programs that would not start on a computer with nothing else installed."""

import re
import struct
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import package_release  # noqa: E402


def windows_program(*dlls):
    """A 64-bit program that does nothing but name the libraries it needs."""
    head, start = 0x400, 0x1000
    names = 20 * (len(dlls) + 1)
    table, strings = b"", b""
    for dll in dlls:
        table += struct.pack("<IIIII", 0, 0, 0, start + names + len(strings), 0)
        strings += dll.encode() + b"\0"
    body = table + bytes(20) + strings
    optional = bytearray(240)
    struct.pack_into("<H", optional, 0, 0x20B)
    struct.pack_into("<II", optional, 112 + 8, start, len(body))
    data = bytearray(b"MZ".ljust(0x3C, b"\0") + struct.pack("<I", 0x80)).ljust(0x80, b"\0")
    data += b"PE\0\0" + struct.pack("<HHIIIHH", 0x8664, 1, 0, 0, 0, len(optional), 0x22) + optional
    data += b".rdata\0\0" + struct.pack("<IIII", len(body), start, len(body), head) + bytes(16)
    return bytes(data.ljust(head, b"\0")) + body


def linux_program(libraries, versions=("GLIBC_2.2.5",)):
    strings, at = b"\0", {}
    for name in (*libraries, *versions):
        at[name] = len(strings)
        strings += name.encode() + b"\0"
    base, first = 0x400000, 64 + 2 * 56
    need = struct.pack("<HHIII", 1, len(versions), at[libraries[0]], 16, 0)
    for i, name in enumerate(versions):
        need += struct.pack("<IHHII", 0, 0, i + 2, at[name], 16 if i + 1 < len(versions) else 0)
    text = first + 16 * (len(libraries) + 4)
    dynamic = b"".join(struct.pack("<qQ", 1, at[name]) for name in libraries)
    dynamic += struct.pack("<qQqQqQqQ", 5, base + text, 0x6FFFFFFE, base + text + len(strings), 0x6FFFFFFF, 1, 0, 0)
    size = text + len(strings) + len(need)
    head = b"\x7fELF\x02\x01\x01".ljust(16, b"\0")
    head += struct.pack("<HHIQQQIHHHHHH", 3, 62, 1, 0, 64, 0, 0, 64, 56, 2, 64, 0, 0)
    segments = struct.pack("<IIQQQQQQ", 1, 5, 0, base, base, size, size, 4096)
    segments += struct.pack("<IIQQQQQQ", 2, 6, first, base + first, base + first, len(dynamic), len(dynamic), 8)
    return head + segments + dynamic + strings + need


def mac_program(*libraries):
    commands = b""
    for name in libraries:
        text = name.encode() + b"\0"
        text += bytes(-len(text) % 8)
        commands += struct.pack("<IIIIII", 0xC, 24 + len(text), 24, 0, 0, 0) + text
    return b"\xcf\xfa\xed\xfe" + struct.pack("<IIIIIII", 0x0100000C, 0, 2, len(libraries), len(commands), 0, 0) + commands


class Packaging(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def missing(self, slug, data):
        program = self.folder / "openvchat-client"
        program.write_bytes(data)
        return package_release.missing_elsewhere(slug, program)

    def test_windows(self):
        self.assertEqual(self.missing("windows-x64", windows_program("KERNEL32.dll", "WS2_32.dll", "CRYPT32.dll")), [])
        self.assertEqual(self.missing("windows-x64", windows_program("KERNEL32.dll", "MSVCP140.dll",
                                                                     "api-ms-win-crt-heap-l1-1-0.dll",
                                                                     "VCRUNTIME140_1.dll", "libssl-3-x64.dll")),
                         ["MSVCP140.dll", "VCRUNTIME140_1.dll", "libssl-3-x64.dll"])

    def test_linux(self):
        self.assertEqual(self.missing("linux-x64", linux_program(["libc.so.6", "libm.so.6"],
                                                                 ["GLIBC_2.2.5", "GLIBC_2.35"])), [])
        # Compared as numbers: 2.9 is older than 2.35, and 2.43 is newer.
        self.assertEqual(self.missing("linux-x64", linux_program(["libc.so.6"], ["GLIBC_2.9"])), [])
        self.assertEqual(self.missing("linux-x64", linux_program(["libc.so.6", "libssl.so.3", "libstdc++.so.6"],
                                                                 ["GLIBC_2.43", "GLIBC_2.2.5"])),
                         ["libssl.so.3", "libstdc++.so.6", "glibc 2.43 or newer"])

    def test_mac(self):
        own = ["/usr/lib/libSystem.B.dylib", "/System/Library/Frameworks/Metal.framework/Versions/A/Metal"]
        self.assertEqual(self.missing("macos-arm64", mac_program(*own)), [])
        brewed = "/opt/homebrew/opt/openssl@4/lib/libssl.4.dylib"
        self.assertEqual(self.missing("macos-arm64", mac_program(*own, brewed)), [brewed])

    def test_wrong_kind_of_program(self):
        for slug, data in (("windows-x64", linux_program(["libc.so.6"])), ("linux-x64", mac_program("/usr/lib/x")),
                           ("macos-arm64", windows_program("KERNEL32.dll")), ("amiga", b"")):
            with self.subTest(slug), self.assertRaises(ValueError):
                self.missing(slug, data)

    def test_package(self):
        program, out = self.folder / "openvchat-client", self.folder / "out.zip"
        program.write_bytes(linux_program(["libc.so.6", "libssl.so.3"]))
        with self.assertRaisesRegex(SystemExit, "libssl.so.3"):
            package_release.package_desktop("linux-x64", program, out)
        self.assertFalse(out.exists())

        program.write_bytes(linux_program(["libc.so.6"]))
        package_release.package_desktop("linux-x64", program, out)
        with zipfile.ZipFile(out) as z:
            names = {n.split("/", 1)[1]: z.getinfo(n) for n in z.namelist()}
            readme = z.read("openvchat-linux-x64/CLIENT-README.md").decode("utf-8")
        for wanted in ("LICENSE", "LICENSE-ADDENDUM.md", "NOTICE", "THIRD-PARTY-NOTICES.txt", "openvchat-client",
                       "Demo/Worlds/Moon Hall/Data/world.wdb", "Demo/Shared/Avatars/Lumen.png"):
            self.assertIn(wanted, names)
        for name in ("openvchat-client", "try-moon-hall.sh", "openvchat-studio.sh"):
            self.assertEqual(names[name].external_attr >> 16 & 0o111, 0o111)
        # Links lead to what is there, or to GitHub.
        for link in re.findall(r"\]\(([^)#]+)", readme):
            self.assertTrue(link in names or link.startswith("https://"), link)
        self.assertIn("](docs/classic-controls.md)", readme)

    def test_stage(self):
        """What the installer installs is what is in the zip, and the uninstaller knows all of it."""
        program, stage = self.folder / "openvchat-client.exe", self.folder / "stage"
        program.write_bytes(windows_program("KERNEL32.dll"))
        package_release.package_desktop("windows-x64", program, self.folder / "out.zip", stage=stage)
        with zipfile.ZipFile(self.folder / "out.zip") as z:
            zipped = {n.split("/", 1)[1]: z.read(n) for n in z.namelist()}
        self.assertEqual({p.relative_to(stage).as_posix(): p.read_bytes() for p in stage.rglob("*") if p.is_file()}, zipped)
        remove = (self.folder / "stage-remove.nsh").read_text(encoding="ascii")
        listed = re.findall(r'StrCpy \$0 "\$INSTDIR\\(.+)"\nStrCpy \$1 "([0-9A-F]{32})"\nCall un.RemoveUnchanged\n', remove)
        self.assertEqual({name.replace("\\", "/") for name, _ in listed}, set(zipped))
        folders = re.findall(r'RMDir "\$INSTDIR\\(.+)"', remove)
        self.assertLess(folders.index("Demo\\Worlds\\Moon Hall\\Data"), folders.index("Demo\\Worlds"))
        package = package_release.Folder()
        for name in ("../outside", "$SYSDIR/x", 'a"b'):
            package.files = {name: (b"x", False)}
            with self.subTest(name), self.assertRaises(ValueError):
                package.write_stage(self.folder / "other")


if __name__ == "__main__":
    unittest.main()
