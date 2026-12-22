"""Old alphabets and UTF-8: the same examples as libvchat's test."""

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from vchatfmt import build, hotlinks, letters, vwp, wdb, worldfolder

EXAMPLES = Path(__file__).resolve().parents[2] / "libvchat/tests/letters.txt"


class Letters(unittest.TestCase):
    def test_examples(self):
        cases = 0
        for line in EXAMPLES.read_text(encoding="utf-8").splitlines():
            if not line or line.startswith("#"):
                continue
            with self.subTest(line):
                if line.startswith("read"):
                    _, page, around, data, text = line.split(" ", 4)
                    self.assertEqual(letters.read(bytes.fromhex(data), int(page), around == "1"), text)
                else:
                    _, data, text = line.split(" ", 2)
                    self.assertEqual(letters.write(text), bytes.fromhex(data))
                    self.assertEqual(letters.read(bytes.fromhex(data)), text)
            cases += 1
        self.assertGreater(cases, 60)

    def test_every_byte_goes_back_to_itself(self):
        every = bytes(range(256))
        for page in letters.CODE_PAGES:
            with self.subTest(page):
                self.assertEqual(letters.encode(letters.decode(every, page), page), every)

    def test_broken_text_can_be_written(self):
        self.assertEqual(letters.write("a\ud83d"), b"a?")       # half an emoji


class Files(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def test_a_world_in_any_language(self):
        for name, thing, words in (("Обсерватория", "Дверь", "Звёзды над крышей.\nЗаходи!"), ("Kütüphane", "Işık", "Işık çok güzel"),
                                   ("🖤", "Сердце 🖤", "Привет 🖤"), ("Œuvre", "café", "Déjà vu…"), ("天文台", "扉", "星がきれい"),
                                   ("Я", "Я", "Я")):
            with self.subTest(name):
                first = words.split("\n")[0]
                build.build_world({"about": words, "things": [
                    {"kind": "room", "name": "зал", "size": [8, 3, 8]},
                    {"kind": "box", "name": thing, "at": [2, 0, 2], "size": [1, 1, 1],
                     "link": {"url": "https://example.org/", "description": first}}]}, str(self.folder / name))
                w = worldfolder.open_world(str(self.folder / name))
                self.assertEqual((w.name, w.about), (name, words))
                self.assertIn(first, w.narrate() + str(w.describe()))
                self.assertIn(thing.lower(), [f.name.lower() for f, _, _ in w.frames()])
                self.assertEqual([(l.object, l.description) for l in w.links], [(thing.lower(), first)])
                self.assertTrue(w.place(thing))
                self.assertEqual(wdb.read(w.world.to_bytes()), w.world)

    def test_an_original_in_russian_can_read_ours(self):
        links = [hotlinks.Hotlink("дверь", hotlinks.PORTAL, server="irc.example.org", channel="#Лобби", description="В лобби…"),
                 hotlinks.Hotlink("я", hotlinks.WEB_LINK, address="https://ru.wikipedia.org/wiki/Чат", description="Чат 🖤")]
        path = self.folder / "hotlinks.txt"
        hotlinks.save(links, path)
        first, second = path.read_bytes().splitlines()
        self.assertEqual(first, '"дверь",VCHAT,irc.example.org,'.encode("cp1251") + "#Лобби".encode() +
                         ',"В лобби…",0,0,1,10000'.encode("cp1251"))
        self.assertEqual(second.split(b",")[0], '"я"'.encode())            # by itself this could be ß
        self.assertEqual(hotlinks.load(path), links)

    def test_an_original_from_russia(self):
        """Spaces and line ends are looked for before letters are: Р ends in a byte that is a space in Latin-1."""
        for codec in ("cp1251", "utf-8"):
            path = self.folder / "hotlinks.txt"
            path.write_bytes('"ТЕАТР",VCHAT,irc.example.org,#ТЕАТР, В ТЕАТР ,0,1,1,5\r\n"Х",URL,http://example.org/,"Привет…"\r\n'.encode(codec))
            theatre, other = hotlinks.load(path)
            self.assertEqual((theatre.object, theatre.channel, theatre.description), ("театр", "#ТЕАТР", "В ТЕАТР"))
            self.assertEqual(other.description, "Привет…")
            self.assertEqual(theatre.spelled_channel(), "#ТЕАТР".encode(codec))    # where the others are
            hotlinks.save([theatre], path)
            self.assertIn("#ТЕАТР".encode(codec), path.read_bytes())
            theatre.channel = "#Кафе"
            self.assertEqual(theatre.spelled_channel(), "#Кафе".encode())

    def test_command_line(self):
        """With its output in a file or a pipe, on a Western Windows."""
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "hotlinks.txt")
            hotlinks.save([hotlinks.Hotlink("Звезда", hotlinks.WEB_LINK, "https://example.org/", description="Карта 🖤")], path)
            done = subprocess.run([sys.executable, "-m", "vchatfmt", "info", path], capture_output=True, check=True,
                                  cwd=EXAMPLES.parents[2] / "python", env={**os.environ, "PYTHONIOENCODING": "cp1252"})
            self.assertIn("звезда: web link".encode(), done.stdout)

    def test_passwords(self):
        png = os.urandom(400)
        for password, codec in (("пароль", "cp1251"), ("clé", "cp1252"), ("я", "cp1251"), ("🖤", "utf-8")):
            data = vwp.encode(png, password)
            self.assertEqual(vwp.read_password(data), password.encode(codec))
            self.assertEqual(vwp.decode(data, password)[0], png)
            with self.assertRaises(ValueError):
                vwp.decode(data, password + "x")
        # Made by the Avatar Wizard on a Greek Windows:
        self.assertEqual(vwp.decode(vwp.encode(png, "κωδικός".encode("cp1253")), "κωδικός")[0], png)


if __name__ == "__main__":
    unittest.main()
