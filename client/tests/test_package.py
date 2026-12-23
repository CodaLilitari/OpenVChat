#!/usr/bin/env python3
"""Unpacks a download and uses what is in it, like somebody who just got it.

    python test_package.py openvchat-client-linux-x64.zip
"""
import os
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "python"))
from vchatfmt import image  # noqa: E402

DOWNLOAD = ""
WINDOWS = os.name == "nt"


class Package(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory(prefix="Загрузки ")
        cls.addClassCleanup(folder.cleanup)
        cls.home = Path(folder.name)
        with zipfile.ZipFile(DOWNLOAD) as z:
            for entry in z.infolist():                  # extract() forgets which files are programs
                os.chmod(z.extract(entry, cls.home), entry.external_attr >> 16)
        cls.folder, = (p for p in cls.home.iterdir() if p.is_dir())
        cls.env = dict(os.environ, HOME=str(cls.home), LOCALAPPDATA=str(cls.home))

    def start(self, name, *options):
        """Whatever this system calls it."""
        for file in (self.folder / name, self.folder / f"{name}.exe", self.folder / f"{name}.cmd", self.folder / f"{name}.sh"):
            if file.is_file():
                return subprocess.run([str(file), *options], env=self.env, cwd=self.home, timeout=180,
                                      stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.fail(f"there is no {name} in {sorted(p.name for p in self.folder.iterdir())}")

    def test_client(self):
        done = self.start("openvchat-client", "--version")
        self.assertEqual((done.returncode, done.stdout.split()[:1]), (0, [b"openvchat-client"]))

    def test_moon_hall(self):
        shot = self.home / "луна.png"
        done = self.start("Try Moon Hall" if WINDOWS else "try-moon-hall", "--headless", "--screenshot", str(shot))
        self.assertEqual(done.returncode, 0, done.stdout)
        until = time.monotonic() + 60                   # on Windows, the client is still at it
        while True:
            try:
                view = image.read_png(shot.read_bytes())
                break
            except (OSError, ValueError):
                self.assertLess(time.monotonic(), until, "no picture came")
                time.sleep(0.2)
        colours = {view.pixel(x, y) for x in range(0, view.width, 40) for y in range(0, view.height, 40)}
        self.assertGreater(len(colours), 12)

    def test_tools(self):
        if not WINDOWS:                                 # there they bring their own Python
            looked = subprocess.run(["python3", "-c", "import tkinter; tkinter.Tk().destroy()"], stderr=subprocess.DEVNULL)
            if looked.returncode:
                self.skipTest("no Tk, or no display")
        for name in ("OpenVChat-Studio", "OpenVChat-Assets") if WINDOWS else ("openvchat-studio", "openvchat-assets"):
            with self.subTest(name):
                done = self.start(name, "--smoke-test")
                self.assertEqual(done.returncode, 0, done.stdout)


if __name__ == "__main__":
    DOWNLOAD = sys.argv.pop(1)
    unittest.main()
