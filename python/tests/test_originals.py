"""Checks vchatfmt against your own V-Chat files. Skipped unless you point it at them.

    OPENVCHAT_ORIGINALS=/path/to/V-Chat python -m unittest discover -s tests

The folder can be a V-Chat installation, an unpacked installer, or the output of
tools/extract_originals.sh; files are found by name anywhere below it. The
emulator check also needs the unicorn package (pip install unicorn).
"""
import hashlib
import os
import sys
import unittest

HERE = os.path.dirname(__file__)
sys.path.insert(0, os.path.join(HERE, ".."))

from vchatfmt import avatar, hotlinks, palette, png8, wdb  # noqa: E402

ROOT = os.environ.get("OPENVCHAT_ORIGINALS")
VCHAT20_220 = "59e0752f968716fcdfe402a2a63632dfe7b62207ad3ef4f38fdbcc6243b5d412"
AVAWIZ2_108 = "e7035c2c1096deeecf87ffb83b7dcee89528b28cc31a2439e3d6bae0c403d68e"
VCHATHLP_220 = "8c865970c2cf6e3c8a87138d0bbf7490440aad836a2048cd1fed7e343548d9bd"


def find(predicate):
    found = []
    for folder, _, names in os.walk(ROOT, followlinks=True):
        for name in names:
            path = os.path.join(folder, name)
            if predicate(name.lower(), path.lower()):
                found.append(path)
    return sorted(found)


def read(path):
    with open(path, "rb") as f:
        return f.read()


def by_hash(name, digest):
    for path in find(lambda n, p: n == name):
        if hashlib.sha256(read(path)).hexdigest() == digest:
            return path
    return None


@unittest.skipUnless(ROOT, "set OPENVCHAT_ORIGINALS to a folder holding your V-Chat files")
class OriginalFiles(unittest.TestCase):
    def test_worlds_round_trip(self):
        paths = find(lambda n, p: n.endswith(".wdb"))
        if not paths:
            self.skipTest("no .wdb files found")
        for path in paths:
            with self.subTest(world=path):
                data = read(path)
                world = wdb.read(data)
                self.assertEqual(world.to_bytes(), data)
                self.assertEqual(world.problems(), [])

    def test_avatars(self):
        paths = find(lambda n, p: n.endswith(".png") and "avatar" in p)
        if not paths:
            self.skipTest("no avatars found")
        for path in paths:
            with self.subTest(avatar=path):
                av = avatar.load(path)
                self.assertEqual(av.problems(), [])
                again = png8.read(avatar.to_png(av))
                self.assertEqual((again.pixels, again.palette), (av.image.pixels, av.image.palette))

    def test_hotlinks_round_trip(self):
        paths = find(lambda n, p: n == "hotlinks.txt")
        if not paths:
            self.skipTest("no hotlinks.txt found")
        for path in paths:
            with self.subTest(file=path):
                links = hotlinks.load(path)
                self.assertEqual(hotlinks.read(hotlinks.write(links)), links)

    def test_palettes_round_trip(self):
        paths = [p for p in find(lambda n, p: n == "world.pal") if palette.client_problem(read(p)) is None]
        if not paths:
            self.skipTest("no world palettes found")
        for path in paths:
            with self.subTest(file=path):
                self.assertEqual(palette.load(path).to_bytes(), read(path))

    def test_gesture_table_matches_the_programs(self):
        checked = 0
        for name, digest, offset in (("vchat20.exe", VCHAT20_220, 0x6EA60), ("avawiz2.exe", AVAWIZ2_108, 0x11B88)):
            path = by_hash(name, digest)
            if path:
                table = avatar.timeline_bytes()
                self.assertEqual(read(path)[offset:offset + len(table)], table, path)
                checked += 1
        if not checked:
            self.skipTest("neither vchat20.exe 2.0.0.220 nor AvaWiz2.exe 2.0.0.108 found")

    def test_private_avatars_match_vchathlp(self):
        dll = by_hash("vchathlp.dll", VCHATHLP_220)
        if not dll:
            self.skipTest("vchathlp.dll 2.0.0.220 not found")
        try:
            sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
            from vchathlp_emu import VchathlpEmulator
        except ImportError:
            self.skipTest("the emulator check needs: pip install unicorn")
        from vchatfmt import vwp
        pngs = find(lambda n, p: n.endswith(".png") and "avatar" in p)[:10]
        for i, path in enumerate(pngs):
            with self.subTest(avatar=path):
                png = read(path)
                emu = VchathlpEmulator(dll, tick=1000 + i)
                ours = vwp.encode(png, f"pw{i}", key=vwp.key_from_tick(1000 + i))
                self.assertEqual(emu.encode(png, f"pw{i}".encode()), ours)
                self.assertEqual(emu.decode_in_place(ours), (png, vwp.signature(ours)))
                self.assertEqual(emu.check_password(ours, f"pw{i}".encode()), 0)


if __name__ == "__main__":
    unittest.main()
