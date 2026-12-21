"""Files made to hurt the reader. Worlds and avatars come from strangers, so each of these must be
refused with a FormatError, quickly, and without filling the memory."""
import struct
import time
import unittest
import zlib

from vchatfmt import _binary, avatar, gif, image, png8, wdb
from vchatfmt._binary import FormatError


def chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def png(width, height, idat, depth=8, colour_type=3):
    return (png8.SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, depth, colour_type, 0, 0, 0))
            + chunk(b"PLTE", b"\0\xff\0") + chunk(b"IDAT", idat) + chunk(b"IEND", b""))


def nested_world(depth):
    world = wdb.World()
    world.root = wdb.Frame()
    at = world.root
    for _ in range(depth - 1):
        at.children = [wdb.Frame()]
        at = at.children[0]
    return world.to_bytes()


class HostilePictures(unittest.TestCase):
    def test_a_png_cut_anywhere_is_refused(self):
        good = png8.write(png8.IndexedImage(2, 2, bytearray(4), [(0, 255, 0)]))
        for keep in range(len(good)):
            for read in (png8.read, image.read_png):
                with self.assertRaises(FormatError):
                    read(good[:keep])

    def test_a_png_inflates_no_further_than_its_size(self):
        packer = zlib.compressobj(9)
        bomb = b"".join(packer.compress(bytes(1 << 20)) for _ in range(256)) + packer.flush()   # 256 MB
        started = time.monotonic()
        self.assertEqual(len(png8.read(png(4, 4, bomb)).pixels), 16)
        self.assertEqual(len(image.read_png(png(4, 4, bomb)).rgba), 64)
        self.assertLess(time.monotonic() - started, 5)

    def test_pictures_that_claim_to_be_enormous(self):
        for read in (png8.read, image.read_png, avatar.read):
            with self.assertRaises(FormatError):
                read(png(0xFFFFFFFF, 0xFFFFFFFF, zlib.compress(b"\0")))
        header = b"GIF89a" + struct.pack("<HHBBB", 65535, 65535, 0x80, 0, 0) + bytes(6)
        with self.assertRaises(FormatError):
            gif.read(header + b"," + struct.pack("<HHHHB", 0, 0, 1, 1, 0) + b"\x02\x02\x44\x01\x00;")
        small = b"GIF89a" + struct.pack("<HHBBB", 1, 1, 0x80, 0, 0) + bytes(6)
        with self.assertRaises(FormatError):
            gif.read(small + b"," + struct.pack("<HHHHB", 0, 0, 65535, 65535, 0) + b"\x02\x02\x44\x01\x00;")

    def test_damaged_pictures_raise_format_errors_only(self):
        with self.assertRaises(FormatError):
            png8.read(png(4, 4, b"this is not zlib data"))
        with self.assertRaises(FormatError):
            png8.read(png8.SIGNATURE + chunk(b"IHDR", b"short") + chunk(b"IEND", b""))
        whole = gif.write(png8.IndexedImage(4, 4, bytearray(16), [(0, 0, 0), (255, 255, 255)]))
        for keep in range(len(whole) - 8):
            try:
                gif.read(whole[:keep])       # a GIF may end early and still show what it has
            except FormatError:
                pass

    def test_interlaced_pictures_still_open(self):
        # 3 x 3 grey, interlaced: passes 1, 4, 5, 6 and 7 hold pixels.
        rows = (bytes((0, 10)) + bytes((0, 20)) + bytes((0, 30, 40)) + bytes((0, 50)) + bytes((0, 60))
                + bytes((0, 70, 80, 90)))
        data = (png8.SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", 3, 3, 8, 0, 0, 0, 1))
                + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
        picture = image.read_png(data)
        self.assertEqual(picture.pixel(0, 0), (10, 10, 10, 255))
        self.assertEqual(picture.pixel(2, 1), (90, 90, 90, 255))


class HostileWorlds(unittest.TestCase):
    def test_frames_nested_without_end(self):
        wdb.read(nested_world(_binary.MAX_FRAME_DEPTH))
        with self.assertRaises(FormatError):
            wdb.read(nested_world(_binary.MAX_FRAME_DEPTH + 1))


if __name__ == "__main__":
    unittest.main()
