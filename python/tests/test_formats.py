"""Tests for vchatfmt that need no V-Chat files.

Run from the python/ folder:  python -m unittest discover -s tests
"""
import math
import os
import struct
import sys
import unittest
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))

from vchatfmt import FormatError, avatar, hotlinks, palette, png8, vwp, wdb  # noqa: E402
from vchatfmt._binary import F32  # noqa: E402


def sample_world():
    mesh = wdb.Mesh(
        vertices=[(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)],
        normals=[(0, 0, -1)],
        faces=[wdb.Face([0, 1, 2], [0, 0, 0], surface=0, flags=wdb.WRAP_U),
               wdb.Face([0, 2, 3], [0, 0, 0], surface=1, flags=wdb.WRAP_U | wdb.WRAP_V)],
        quality=wdb.QUALITY_GOURAUD,
        uvs=[(0, 1), (1, 1), (1, 0), (0, 0)],
        vertex_colours=[0xFFFFFFFF] * 4,
        surfaces=[wdb.Surface(texture="floor.gif"),
                  wdb.Surface(colour=0xFF336699, material_flag=1, material_unused=0.5, specular_power=12)])
    lamp = wdb.Light(type=wdb.LIGHT_POINT, colour=0xFFFFEEDD, linear=0.1, padding=b"\xcd\xcc")
    spinner = wdb.Frame(name="SPIN0100", rotation_axis=(0, 1, 0), rotation_angle=0.1745, meshes=[mesh])
    root = wdb.Frame(children=[wdb.Frame(name="avatar"), wdb.Frame(name="camera1", lights=[lamp]), spinner])
    return wdb.World(background=0xFF102030, walls=[wdb.Wall(-5, -5, 5, -5), wdb.Wall(5, -5, 5, 5)],
                     top=9.5, bottom=-1.25, root=root)


class WorldTests(unittest.TestCase):
    def test_round_trip(self):
        data = sample_world().to_bytes()
        again = wdb.read(data)
        self.assertEqual(again.to_bytes(), data)
        self.assertEqual(again.walls[1], wdb.Wall(5, -5, 5, 5))
        self.assertEqual(again.find("spin0100").meshes[0].faces[1].flags, 3)
        self.assertEqual(again.textures(), ["floor.gif"])
        self.assertEqual(again.problems(), [])

    def test_header_layout(self):
        data = sample_world().to_bytes()
        self.assertEqual(data[:4], b"WDBV")
        self.assertEqual(struct.unpack_from("<IIH", data, 4), (4, 0xFF102030, 2))
        self.assertEqual(struct.unpack_from("<4d", data, 14), (-5.0, -5.0, 5.0, -5.0))
        self.assertEqual(struct.unpack_from("<2d", data, 14 + 64), (9.5, -1.25))

    def test_light_padding_survives(self):
        world = wdb.read(sample_world().to_bytes())
        self.assertEqual(world.find("camera1").lights[0].padding, b"\xcd\xcc")

    def test_nan_bits_survive(self):
        world = sample_world()
        odd_nan = b"\x01\x00\x80\x7f"          # a signalling NaN with a payload
        world.root.velocity = (F32(odd_nan), 0.0, 0.0)
        data = world.to_bytes()
        self.assertIn(odd_nan, data)
        self.assertEqual(wdb.read(data).to_bytes(), data)

    def test_rejects_bad_files(self):
        data = sample_world().to_bytes()
        with self.assertRaises(FormatError):
            wdb.read(b"WDBX" + data[4:])
        with self.assertRaises(FormatError):
            wdb.read(data[:4] + struct.pack("<I", 3) + data[8:])
        with self.assertRaises(FormatError):
            wdb.read(data + b"\0")
        with self.assertRaises(FormatError):
            wdb.read(data[:-1])

    def test_problems(self):
        world = sample_world()
        mesh = world.find("spin0100").meshes[0]
        mesh.faces[0].surface = 7
        mesh.uvs.pop()
        found = " ".join(world.problems())
        self.assertIn("surface 7", found)
        self.assertIn("texture coordinates", found)

    def test_face_data_limit(self):
        mesh = wdb.Mesh(vertices=[(0, 0, 0)] * 3, uvs=[(0, 0)] * 3, vertex_colours=[0] * 3,
                        faces=[wdb.Face([0, 1, 2])] * 9000, surfaces=[wdb.Surface()])
        with self.assertRaises(FormatError):
            wdb.World(root=wdb.Frame(meshes=[mesh])).to_bytes()


class PrivateAvatarTests(unittest.TestCase):
    # Made by the original vchathlp.dll (export #4, run in tools/vchathlp_emu.py)
    # with GetTickCount() returning 1 and the password "pw".
    PAYLOAD = b"OpenVChat test payload: not a real PNG."
    ORIGINAL = bytes.fromhex(
        "01b7a15359f24eaab22ab4ef5578616069a964297a4a4fb13a3b49388a48b51948e32e16ca3f0d15b85e39ddb6474aaa0c")

    def test_key_from_tick_follows_the_c_runtime(self):
        # srand(1); rand() gives 41, 18467, 6334, 26500, 19169; each % 254 + 1
        self.assertEqual(list(vwp.key_from_tick(1)), [42, 180, 239, 85, 120])

    def test_matches_the_original_encoder(self):
        self.assertEqual(vwp.encode(self.PAYLOAD, "pw", key=vwp.key_from_tick(1)), self.ORIGINAL)

    def test_decodes_the_original(self):
        self.assertEqual(vwp.decode(self.ORIGINAL, "pw"), (self.PAYLOAD, "pw"))
        self.assertEqual(vwp.read_password(self.ORIGINAL), b"pw")
        self.assertEqual(vwp.signature(self.ORIGINAL), 0x19DE)

    def test_round_trip_and_layout(self):
        payload = bytes(range(256)) * 40
        data = vwp.encode(payload, "Secret-123", key=b"\x05\x06\x07\x08\x09")
        self.assertEqual(data[0], 1)
        self.assertEqual(data[len(data) // 5:len(data) // 5 + 5], b"\x05\x06\x07\x08\x09")
        self.assertEqual(len(data), len(payload) + 1 + 7 + len("Secret-123"))
        self.assertEqual(vwp.decode(data), (payload, "Secret-123"))
        self.assertTrue(vwp.is_private_avatar(data))

    def test_wrong_password(self):
        with self.assertRaises(FormatError):
            vwp.decode(self.ORIGINAL, "nope")

    def test_password_rules(self):
        for bad in ("", "x" * 65, "has space"):
            with self.assertRaises(FormatError):
                vwp.encode(b"data", bad)
        image = bytes(200)
        self.assertEqual(vwp.decode(vwp.encode(image, "has space", allow_spaces=True))[1], "has space")
        self.assertEqual(vwp.decode(vwp.encode(image, "x" * 64))[1], "x" * 64)
        with self.assertRaises(FormatError):
            vwp.encode(b"tiny", "x" * 64)      # the original would read past the image's end

    def test_not_a_private_avatar(self):
        self.assertFalse(vwp.is_private_avatar(b"\x89PNG\r\n\x1a\n" + bytes(100)))


def make_frames():
    pal = [(0, 255, 0), (0, 0, 0), (255, 255, 255)] + [(i, i, i) for i in range(253)]
    frames = []
    for n in range(avatar.FRAME_COUNT):
        pixels = bytearray(avatar.FRAME_SIZE * avatar.FRAME_SIZE)
        for i in range(n * 100, n * 100 + 50):
            pixels[i] = 1 + (n % 2)
        frames.append(png8.IndexedImage(avatar.FRAME_SIZE, avatar.FRAME_SIZE, pixels, pal))
    return frames


class AvatarTests(unittest.TestCase):
    def test_strip_round_trip(self):
        frames = make_frames()
        av = avatar.from_frames(frames)
        self.assertEqual((av.image.width, av.image.height), (128, 2560))
        self.assertEqual(av.problems(), [])
        back = avatar.read(avatar.to_png(av))
        self.assertEqual([f.pixels for f in back.frames()], [f.pixels for f in frames])
        self.assertEqual(back.transparent_indices(), [0])

    def test_private_strip(self):
        av = avatar.from_frames(make_frames())
        back = avatar.read(avatar.to_vwp(av, "pw"), "pw")
        self.assertEqual(back.image.pixels, av.image.pixels)
        self.assertEqual(back.password, "pw")

    def test_problems(self):
        frames = make_frames()
        for f in frames:
            f.palette[0] = (1, 255, 0)
        av = avatar.from_frames(frames)
        self.assertTrue(any("green" in p for p in av.problems()))
        small = avatar.Avatar(png8.IndexedImage(128, 128, bytearray(128 * 128), [(0, 255, 0)]))
        self.assertTrue(any("2560" in p for p in small.problems()))

    def test_mismatched_palettes(self):
        frames = make_frames()
        frames[3] = png8.IndexedImage(128, 128, frames[3].pixels, [(1, 2, 3)] * 3)
        with self.assertRaises(FormatError):
            avatar.from_frames(frames)

    def test_gesture_table(self):
        self.assertEqual(len(avatar.GESTURES), 12)
        table = avatar.timeline_bytes()
        self.assertEqual(len(table), 544)
        self.assertEqual(struct.unpack_from("<6I", table), (1, 17, 1000, 19, 0, 0))
        wave = avatar.GESTURES[3]
        self.assertEqual([wave.frame_at(t) for t in (0, 250, 600, 1200, 1700, 2000)],
                         [avatar.FRONT, avatar.WAVE_A, avatar.WAVE_B, avatar.WAVE_A, avatar.WAVE_B, avatar.FRONT])
        for g in avatar.GESTURES:
            self.assertEqual(g.steps[-1][1], avatar.FRONT)

    def test_editor_order(self):
        order = sorted(range(20), key=lambda frame: avatar.EDITOR_SLOT[frame])
        self.assertEqual([avatar.FRAMES[f] for f in order[:10]],
                         ["Front", "Back", "Idle A", "Idle B", "Happy", "Sad", "Angry", "Shrug", "Wave A", "Wave B"])


class PngTests(unittest.TestCase):
    def test_all_filters(self):
        width, height = 7, 5
        pixels = bytearray((x * 37 + y * 11) % 5 for y in range(height) for x in range(width))
        raw, prev = bytearray(), bytearray(width)
        for y in range(height):
            line = pixels[y * width:(y + 1) * width]
            kind = y % 5
            out = bytearray()
            for x in range(width):
                a = line[x - 1] if x else 0
                b, c = prev[x], prev[x - 1] if x else 0
                pred = [0, a, b, (a + b) >> 1, png8._paeth(a, b, c)][kind]
                out.append((line[x] - pred) & 0xFF)
            raw += bytes([kind]) + out
            prev = line

        def chunk(kind, body):
            return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
        data = (png8.SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0))
                + chunk(b"PLTE", bytes(15)) + chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b""))
        self.assertEqual(png8.read(data).pixels, pixels)

    def test_rejects_other_pngs(self):
        img = png8.IndexedImage(2, 2, bytearray(4), [(0, 0, 0)])
        data = bytearray(png8.write(img))
        data[24 + 1] = 2                       # colour type 2 (RGB) in IHDR
        data[29:33] = struct.pack(">I", zlib.crc32(bytes(data[12:29])))
        with self.assertRaises(FormatError):
            png8.read(bytes(data))


class PaletteTests(unittest.TestCase):
    def test_round_trip(self):
        pal = palette.Palette([(i, 255 - i, i // 2) for i in range(256)], trailing=b"offl" + bytes(36))
        data = pal.to_bytes()
        self.assertIsNone(palette.client_problem(data))
        self.assertEqual(palette.read(data).to_bytes(), data)
        self.assertEqual(struct.unpack_from("<I", data, 4)[0], len(data) - 8)

    def test_client_rules(self):
        good = palette.Palette([(0, 0, 0)] * 256).to_bytes()
        self.assertIn("version", palette.client_problem(good[:20] + b"\x00\x01" + good[22:]))
        self.assertIn("256", palette.client_problem(good[:22] + b"\x01\x00" + good[24:]))
        self.assertIsNotNone(palette.client_problem(b"JASC-PAL\r\n0100\r\n256\r\n"))
        with self.assertRaises(FormatError):
            palette.Palette([(0, 0, 0)] * 16).to_bytes()


class HotlinkTests(unittest.TestCase):
    TEXT = ('"Door01",VCHAT,irc.example.org,#V-ChatLobby,"Back to the lobby, please",1,0,1,10000\r\n'
            'sign_a,URL,http://example.org/v-chat,"A page, with commas, in quotes"\r\n'
            'portal02 , VCHAT , irc.example.org , #Garden , Garden , 0 , 1 , 1 , 25 , 1,2,3,0,0,1\r\n')

    def test_parse(self):
        door, sign, garden = hotlinks.read(self.TEXT)
        self.assertEqual((door.object, door.kind, door.channel), ("door01", "VCHAT", "#V-ChatLobby"))
        self.assertEqual(door.description, "Back to the lobby, please")
        self.assertEqual((door.editable, door.walk_in, door.enabled, door.reach), (True, False, True, 10000.0))
        self.assertEqual((sign.kind, sign.address, sign.description),
                         ("URL", "http://example.org/v-chat", "A page, with commas, in quotes"))
        self.assertEqual(garden.destination, (1.0, 2.0, 3.0, 0.0, 0.0, 1.0))
        self.assertEqual(garden.reach, 25.0)

    def test_round_trip(self):
        links = hotlinks.read(self.TEXT)
        self.assertEqual(hotlinks.read(hotlinks.write(links)), links)

    def test_whole_file_fails_like_the_client(self):
        for bad in ("door,MSN,x,y\r\n", "\r\n", 'door,"VCHAT,server\r\n'):
            with self.assertRaises(FormatError):
                hotlinks.read(self.TEXT + bad)

    def test_writer_refuses_what_the_client_cannot_read(self):
        with self.assertRaises(FormatError):
            hotlinks.format_line(hotlinks.Hotlink("x", hotlinks.PORTAL, server="", channel="#a"))
        with self.assertRaises(FormatError):
            hotlinks.format_line(hotlinks.Hotlink("x", description='say "hi"'))


class FloatTests(unittest.TestCase):
    def test_f32_keeps_bits(self):
        value = F32(b"\x00\x00\x80\x3f")
        self.assertEqual(value, 1.0)
        self.assertEqual(value.raw, b"\x00\x00\x80\x3f")
        self.assertTrue(math.isnan(F32(b"\x01\x00\x80\x7f")))


if __name__ == "__main__":
    unittest.main()
