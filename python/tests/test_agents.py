"""Tests for the tools agents use: pictures, palettes, world folders, maps, the world builder,
avatars from pictures, and the MCP server.

    python -m unittest discover -s tests

With OPENVCHAT_ORIGINALS set, the world-folder tests also read the shipped Lobby.
"""
import io
import json
import math
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from vchatfmt import (avatar, build, chatproto, gif, hotlinks, image, mapview, palette, png8,  # noqa: E402
                      quantize, vwp, wdb, worldfolder)

try:
    from PIL import Image as PILImage
except ImportError:
    PILImage = None

ORIGINALS = os.environ.get("OPENVCHAT_ORIGINALS")


def lobby():
    for base, _, files in os.walk(ORIGINALS, followlinks=True):
        if os.path.basename(os.path.dirname(base)).lower() == "lobby" and "world.wdb" in [f.lower() for f in files]:
            return os.path.dirname(base)
    return None


def picture(w, h, f):
    pic = image.Image.blank(w, h)
    for y in range(h):
        for x in range(w):
            pic.rgba[4 * (y * w + x):4 * (y * w + x) + 4] = bytes(f(x, y))
    return pic


class Pictures(unittest.TestCase):
    def test_png_round_trip(self):
        pic = picture(23, 17, lambda x, y: (x * 11 % 256, y * 15 % 256, (x * y) % 256, 255 if (x + y) % 3 else 40))
        self.assertEqual(image.read(image.to_png(pic)).rgba, pic.rgba)
        opaque = picture(9, 5, lambda x, y: (x * 20, y * 40, 7, 255))
        data = image.to_png(opaque)
        self.assertEqual(data[25], 2)                        # colour type 2: RGB, as nothing is see-through
        self.assertEqual(image.read(data).rgba, opaque.rgba)

    @unittest.skipUnless(PILImage, "needs Pillow to make test files")
    def test_every_png_kind(self):
        rgba = PILImage.new("RGBA", (37, 29))
        for y in range(29):
            for x in range(37):
                rgba.putpixel((x, y), (x * 7 % 256, y * 9 % 256, (x ^ y) * 5 % 256, 255 if (x * y) % 5 else 0))
        for mode in ("RGBA", "RGB", "L", "LA", "P", "1"):
            for interlace in (False, True):
                with self.subTest(mode=mode, interlace=interlace):
                    src = rgba.convert(mode) if mode != "P" else rgba.convert("RGB").quantize(64)
                    buf = io.BytesIO()
                    src.save(buf, "PNG", interlace=interlace)
                    ours = image.read(buf.getvalue())
                    self.assertEqual(bytes(ours.rgba), src.convert("RGBA").tobytes())

    def test_sixteen_bit_grey(self):
        samples = [0x0000, 0x1234, 0xFFFF, 0x8000, 0x00FF, 0xFF00]
        raw = b"".join(b"\0" + b"".join(struct.pack(">H", v) for v in samples[r * 3:r * 3 + 3]) for r in range(2))
        data = png8.SIGNATURE + png8._chunk(b"IHDR", struct.pack(">IIBBBBB", 3, 2, 16, 0, 0, 0, 0)) + \
            png8._chunk(b"IDAT", zlib.compress(raw)) + png8._chunk(b"IEND", b"")
        pic = image.read(data)
        self.assertEqual([pic.pixel(i % 3, i // 3)[0] for i in range(6)], [v >> 8 for v in samples])

    def test_gif_and_green(self):
        img = png8.IndexedImage(4, 2, bytearray([0, 1, 2, 1, 2, 2, 0, 1]), [(10, 20, 30), (0, 255, 0), (200, 0, 0)])
        data = gif.write(img)
        plain = image.read(data)
        keyed = image.read(data, key_green=True)
        self.assertEqual(plain.pixel(1, 0), (0, 255, 0, 255))
        self.assertEqual(keyed.pixel(1, 0)[3], 0)
        self.assertEqual(keyed.pixel(0, 0), (10, 20, 30, 255))

    def test_resize_keeps_colour_and_clear_edges(self):
        pic = picture(64, 64, lambda x, y: (250, 10, 10, 255) if x < 32 else (0, 0, 0, 0))
        small = pic.resized(16, 16)
        self.assertEqual(small.pixel(2, 2), (250, 10, 10, 255))
        self.assertEqual(small.pixel(13, 2)[3], 0)
        big = picture(4, 4, lambda x, y: (100, 100, 100, 255)).resized(16, 16)
        self.assertEqual(big.pixel(7, 7), (100, 100, 100, 255))


class Palettes(unittest.TestCase):
    def test_few_colours_stay_exact(self):
        pic = picture(10, 10, lambda x, y: (x * 25, 0, 0, 255) if y < 8 else (0, 0, 0, 0))
        idx = quantize.to_indexed(pic)
        self.assertEqual(len(idx.palette), 11)               # ten reds and green
        back = image.from_indexed(idx)
        self.assertEqual(back.pixel(9, 0), (225, 0, 0, 255))
        self.assertEqual(back.pixel(0, 9)[:3], (0, 255, 0))

    def test_many_colours_fit_in_255(self):
        pic = picture(64, 64, lambda x, y: (x * 4, y * 4, (x + y) * 2, 255))
        idx = quantize.to_indexed(pic)
        self.assertLessEqual(len(idx.palette), 255)
        back = image.from_indexed(idx)
        err = max(abs(a - b) for a, b in zip(back.rgba, pic.rgba))
        self.assertLess(err, 40)

    def test_world_palette(self):
        pal = quantize.world_palette({(1, 2, 3): 5, (0, 255, 0): 9})
        self.assertEqual(len(pal), 256)
        self.assertEqual(pal[250], (0, 255, 0))
        self.assertIsNone(palette.client_problem(palette.Palette(pal).to_bytes()))
        # Plain colours are there exactly, however colourful the textures are, but don't take all the room.
        textures = {(r, g, 40): 9 for r in range(0, 256, 5) for g in range(0, 250, 5)}
        plain = [(71, 239, 182), (0, 255, 0), (255, 255, 255)] + [(1, i, 200) for i in range(200)]
        pal = quantize.world_palette(textures, plain)
        self.assertEqual((len(pal), pal[250], pal.count((255, 255, 255))), (256, (0, 255, 0), 1))
        self.assertIn((71, 239, 182), pal)
        self.assertEqual(sum(c[2] == 200 for c in pal), 117)


SPEC = {
    "about": "A test hall.",
    "background": "#101018",
    "textures": {"stone": "stone.png", "strip": "strip.png"},
    "entry": {"at": [0, -5], "facing": 0},
    "things": [
        {"kind": "room", "name": "hall", "size": [16, 5, 14], "floor": "stone", "walls": "#5a3a2a",
         "ceiling": "#202028", "tile": 2},
        {"kind": "box", "name": "altar", "at": [0, 0, 4], "size": [2, 1, 1], "surface": "#c0c0c0", "solid": True},
        {"kind": "panel", "name": "banner", "at": [0, 1.5, 6.9], "size": [3, 2], "facing": 180, "surface": "strip",
         "animated": {"frames": 4, "seconds_each": 0.25}, "link": {"url": "https://example.org/", "description": "Ours"}},
        {"kind": "column", "name": "pillar", "at": [-5, 0, 0], "radius": 0.4, "height": 3, "spin": -1.5,
         "solid": True},
        {"kind": "portal", "name": "door", "at": [7.9, 0, 0], "size": [1.6, 2.6], "facing": 270,
         "server": "irc.example.org", "channel": "Lobby"},
    ],
}


def make_textures(folder):
    image.save_png(picture(100, 60, lambda x, y: (x * 2, y * 4, 90, 255)), os.path.join(folder, "stone.png"))
    image.save_png(picture(32, 200, lambda x, y: (255 * ((y // 50) % 2), 0, 255, 255)), os.path.join(folder, "strip.png"))


def frames_by_name(world):
    return {f.name: f for f, _ in world.walk()}


class Builder(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        make_textures(self.tmp.name)
        self.folder = os.path.join(self.tmp.name, "Hall")
        self.report = build.build_world(SPEC, self.folder, self.tmp.name)
        self.world = wdb.load(os.path.join(self.folder, "Data", "world.wdb"))

    def tearDown(self):
        self.tmp.cleanup()

    def test_files(self):
        data = os.path.join(self.folder, "Data")
        self.assertEqual(sorted(os.listdir(data)), ["about.txt", "hotlinks.txt", "world.pal", "world.wdb"])
        with open(os.path.join(data, "world.pal"), "rb") as f:
            self.assertIsNone(palette.client_problem(f.read()))
        self.assertEqual(worldfolder.open_world(self.folder).check(), [])
        stone = gif.load(os.path.join(self.folder, "Images", "stone.gif"))
        self.assertEqual((stone.width, stone.height), (128, 64))
        strip = gif.load(os.path.join(self.folder, "Images", "strip.gif"))
        self.assertEqual((strip.width, strip.height), (32, 4 * 64))   # each 50-high frame becomes 64

    def test_names_links_and_walls(self):
        frames = frames_by_name(self.world)
        for name in ("hall", "altar", "anim0425banner", "pillar", "portal01", "avatar", "camera1"):
            self.assertIn(name, frames)
        links = hotlinks.load(os.path.join(self.folder, "Data", "hotlinks.txt"))
        self.assertEqual([(l.object, l.kind) for l in links],
                         [("anim0425banner", hotlinks.WEB_LINK), ("portal01", hotlinks.PORTAL)])
        self.assertEqual(links[1].channel, "#Lobby")
        self.assertTrue(links[1].walk_in)
        self.assertIn("door is named portal01", " ".join(self.report["notes"]))
        self.assertEqual(len(self.world.walls), 4 + 4 + 12)          # room, altar, pillar
        self.assertAlmostEqual(self.world.bottom, 1.5)
        self.assertAlmostEqual(self.world.top, 4.7)

    def test_entry_and_spin(self):
        frames = frames_by_name(self.world)
        avatar_frame = frames["avatar"]
        self.assertEqual(tuple(round(c, 5) for c in avatar_frame.transform[12:15]), (0.0, 1.6, -5.0))
        self.assertEqual(tuple(round(c, 5) for c in avatar_frame.transform[8:11]), (0.0, 0.0, 1.0))   # facing north
        pillar = frames["pillar"]
        self.assertEqual(tuple(pillar.rotation_axis), (0.0, 1.0, 0.0))
        self.assertAlmostEqual(pillar.rotation_angle, math.radians(358.5), places=5)

    def test_faces_look_the_right_way(self):
        """Every face's corners run clockwise seen from the side its normal points to (Direct3D's front)."""
        for frame, _ in self.world.walk():
            for mesh in frame.meshes:
                for face in mesh.faces:
                    p = [mesh.vertices[i] for i in face.vertices]
                    a = [p[1][k] - p[0][k] for k in range(3)]
                    b = [p[2][k] - p[0][k] for k in range(3)]
                    n = (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
                    stored = mesh.normals[face.normals[0]]
                    self.assertGreater(sum(n[k] * stored[k] for k in range(3)), 0, f"{frame.name}: a face is turned")

    def test_room_faces_inward_and_textures_read_right(self):
        hall = frames_by_name(self.world)["hall"]
        mesh = hall.meshes[0]
        floor = [f for f in mesh.faces if mesh.normals[f.normals[0]] == (0.0, 1.0, 0.0)][0]
        corners = {tuple(round(c, 3) for c in mesh.vertices[v]): mesh.uvs[v] for v in floor.vertices}
        self.assertEqual(corners[(-8.0, 0.0, -7.0)], (0.0, 0.0))      # south-west corner: the picture's bottom left
        self.assertEqual(corners[(8.0, 0.0, 7.0)], (8.0, 7.0))        # tiled every 2 units
        banner = frames_by_name(self.world)["anim0425banner"]
        bm = banner.meshes[0]
        front = bm.faces[0]
        world = [worldfolder._apply(list(banner.transform), bm.vertices[v]) for v in front.vertices]
        uv = [bm.uvs[v] for v in front.vertices]
        # Seen from the room (south of it, looking north), the banner's left is west: u = 0 there.
        west = min(range(4), key=lambda i: (world[i][0], world[i][1]))
        self.assertEqual(uv[west], (0.0, 0.0))

    def test_bad_descriptions(self):
        with tempfile.TemporaryDirectory() as out:
            for spec, words in (({"things": [{"kind": "blob"}]}, "unknown kind"),
                                ({"things": [{"kind": "box", "size": [1, 2]}]}, "size should be 3 numbers"),
                                ({"things": [{"kind": "box", "size": [1, 1, 1], "surface": "nope"}]}, "neither a texture"),
                                ({"things": [{"kind": "portal", "size": [1, 2], "server": "s"}]}, "needs a channel"),
                                ({"textures": {"x": "missing.png"}}, "no file")):
                with self.assertRaises(Exception) as caught:
                    build.build_world(spec, os.path.join(out, "w"), out)
                self.assertIn(words, str(caught.exception))


class Worlds(unittest.TestCase):
    def test_describe_and_map_a_built_world(self):
        with tempfile.TemporaryDirectory() as tmp:
            make_textures(tmp)
            build.build_world(SPEC, os.path.join(tmp, "Hall"), tmp)
            w = worldfolder.open_world(os.path.join(tmp, "Hall", "Data", "world.wdb"))
            d = w.describe()
            self.assertEqual(d["entry"]["facing"], "north")
            self.assertEqual([p["channel"] for p in d["portals"]], ["#Lobby"])
            self.assertTrue(d["portals"][0]["walk_in"])
            self.assertEqual(d["web_links"][0]["address"], "https://example.org/")
            self.assertEqual(d["spinning"], ["pillar"])
            text = w.narrate(d)
            self.assertIn("facing north", text)
            self.assertIn("#Lobby", text)
            pic, key = mapview.draw(w, 300)
            self.assertLessEqual(max(pic.width, pic.height), 300)
            self.assertEqual([n["kind"] for n in key["numbers"]], ["portal", "web link"])
            x, y = mapview.to_pixels(key, 0, -5)                       # the entry point is drawn yellow
            self.assertEqual(pic.pixel(int(x), int(y))[:3], mapview.ENTRY)

    @unittest.skipUnless(ORIGINALS, "set OPENVCHAT_ORIGINALS to read the shipped Lobby")
    def test_lobby(self):
        path = lobby()
        self.assertIsNotNone(path)
        w = worldfolder.open_world(path)
        d = w.describe()
        self.assertEqual(len(d["portals"]), 7)
        self.assertEqual(len(d["web_links"]), 10)
        self.assertEqual(d["entry"]["facing"], "north-east")
        self.assertEqual(w.check(), [])
        self.assertIn(path, worldfolder.find_worlds(os.path.dirname(path)))


class Avatars(unittest.TestCase):
    def test_one_picture(self):
        pic = picture(60, 90, lambda x, y: (200, y * 2, 40, 255) if (x - 30) ** 2 + (y - 50) ** 2 < 800 else (0, 0, 0, 0))
        av = avatar.from_pictures([pic])
        self.assertEqual(av.problems(), [])
        frames = av.frames()
        self.assertTrue(all(f.pixels == frames[0].pixels for f in frames))
        green = av.transparent_indices()[0]
        self.assertEqual(frames[0].pixels[0], green)                    # the corner is see-through
        self.assertNotEqual(frames[0].pixels[127 * 128 + 64], green)    # it stands on the bottom edge

    def test_twenty_pictures(self):
        pics = [picture(128, 128, lambda x, y, n=n: (n * 12, 0, 0, 255)) for n in range(20)]
        av = avatar.from_pictures(pics)
        self.assertEqual(len({bytes(f.pixels) for f in av.frames()}), 20)
        with self.assertRaises(Exception):
            avatar.from_pictures(pics[:3])


class ChatProtocol(unittest.TestCase):
    """V-Chat's messages on IRC, as read from vchat20.exe and chatwrap.dll (not yet tried against the client)."""

    def test_place(self):
        data = chatproto.encode_place(chatproto.Place(1.5, -2.0, 3.25, 64))
        self.assertEqual(len(data), 17)
        self.assertEqual(data[:3], b"\x00\x01U")
        self.assertEqual(data[3], (sum(data) - data[3]) & 0xFF)
        back = chatproto.decode(data)
        self.assertEqual((back.x, back.y, back.z, back.heading), (1.5, -2.0, 3.25, 64))
        self.assertAlmostEqual(back.bearing, 0.0)                          # heading 64 is north
        self.assertIsNone(chatproto.decode(data[:3] + bytes([data[3] ^ 1]) + data[4:]))   # bad checksum
        self.assertEqual(chatproto.heading_from_bearing(90), 0)            # east
        self.assertEqual(chatproto.heading_from_bearing(180), 192)         # south

    def test_avatar(self):
        data = chatproto.encode_avatar(chatproto.AvatarNote("Duggan.png"))
        back = chatproto.decode(data)
        self.assertEqual(back.file, "Duggan.png")
        self.assertEqual(len(data), 4 + 4 + len("Duggan.png") + 1 + 2)

    def test_avatar_extra(self):
        # LoadImage's pwChecksum: 0 for every extension but .vwp, whose value is
        # vchathlp export #6's signature of the file's key (see chatproto).
        self.assertEqual(chatproto.avatar_extra("Duggan.png", b"not an image"), 0)
        self.assertEqual(chatproto.avatar_extra("Mine.vwp"), 0)          # no bytes, no checksum
        locked = vwp.encode(b"\x89PNG" + b"x" * 64, "secret", key=b"\x01\x02\x03\x04\x05")
        self.assertEqual(chatproto.avatar_extra("Mine.vwp", locked), vwp.signature(locked))
        self.assertNotEqual(chatproto.avatar_extra("Mine.VWP", locked), 0)
        note = chatproto.AvatarNote("Mine.vwp", extra=chatproto.avatar_extra("Mine.vwp", locked),
                                    private=True)
        back = chatproto.decode(chatproto.encode_avatar(note, nick="alpha", channel="#room",
                                                        key=b"\x07\xf1"),
                                nick="alpha", channel="#room")
        self.assertEqual(back.extra, vwp.signature(locked))

    def test_quoting(self):
        raw = bytes(range(256)) + b"\\\x01\x10\x00\n\r"
        quoted = chatproto.quote(raw)
        for bad in (b"\x00", b"\n", b"\r", b"\x01"):
            self.assertNotIn(bad, quoted)
        self.assertEqual(chatproto.unquote(quoted), raw)
        message = chatproto.ctcp("X-VCHAT", chatproto.encode_place(chatproto.Place(0, 0, 0, 0)))
        tag, data = chatproto.split_ctcp(message)
        self.assertEqual(tag, "X-VCHAT")
        self.assertEqual(chatproto.decode(data).heading, 0)

    def test_gestures(self):
        self.assertEqual(chatproto.gesture_action("wave"), "waves")
        self.assertEqual(chatproto.gesture_action("looks sad"), "looks sad")
        self.assertIsNone(chatproto.gesture_action("dance"))


class McpServer(unittest.TestCase):
    def setUp(self):
        self.proc = subprocess.Popen([sys.executable, "-m", "openvchat_mcp"], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, cwd=os.path.dirname(HERE))
        self.next_id = 0

    def tearDown(self):
        self.proc.stdin.close()
        self.proc.wait(timeout=10)
        self.proc.stdout.close()

    def ask(self, method, params=None):
        self.next_id += 1
        msg = {"jsonrpc": "2.0", "id": self.next_id, "method": method}
        if params is not None:
            msg["params"] = params
        self.proc.stdin.write((json.dumps(msg) + "\n").encode())
        self.proc.stdin.flush()
        reply = json.loads(self.proc.stdout.readline())
        self.assertEqual(reply["id"], self.next_id)
        return reply

    def call(self, name, **arguments):
        return self.ask("tools/call", {"name": name, "arguments": arguments})["result"]

    def test_session(self):
        init = self.ask("initialize", {"protocolVersion": "2025-03-26", "capabilities": {},
                                       "clientInfo": {"name": "test", "version": "1"}})["result"]
        self.assertEqual(init["protocolVersion"], "2025-03-26")
        self.assertIn("tools", init["capabilities"])
        self.proc.stdin.write(b'{"jsonrpc":"2.0","method":"notifications/initialized"}\n')
        names = [t["name"] for t in self.ask("tools/list")["result"]["tools"]]
        for name in ("describe_world", "map_world", "check_world", "build_world", "world_example",
                     "make_avatar", "describe_avatar", "list_gestures", "find_worlds"):
            self.assertIn(name, names)
        self.assertEqual(self.ask("ping")["result"], {})
        self.assertEqual(self.ask("no/such")["error"]["code"], -32601)
        with tempfile.TemporaryDirectory() as tmp:
            make_textures(tmp)
            example = self.call("world_example")["structuredContent"]["example"]
            self.assertIn("things", example)
            built = self.call("build_world", spec=SPEC, folder=os.path.join(tmp, "Hall"), base_dir=tmp)
            self.assertFalse(built.get("isError"), built["content"][0]["text"])
            self.assertEqual(built["structuredContent"]["problems"], [])
            again = self.call("build_world", spec=SPEC, folder=os.path.join(tmp, "Hall"), base_dir=tmp)
            self.assertTrue(again["isError"])                         # no silent overwrite
            described = self.call("describe_world", world=os.path.join(tmp, "Hall"))
            self.assertIn("#Lobby", described["content"][0]["text"])
            mapped = self.call("map_world", world=os.path.join(tmp, "Hall"), size=256)
            self.assertEqual(mapped["content"][-1]["type"], "image")
            self.assertEqual(self.call("check_world", world=os.path.join(tmp, "Hall"))["structuredContent"]["problems"], [])
            found = self.call("find_worlds", root=tmp)["structuredContent"]["worlds"]
            self.assertEqual([w["name"] for w in found], ["Hall"])
            pic = os.path.join(tmp, "me.png")
            image.save_png(picture(40, 80, lambda x, y: (90, 40, 200, 255) if 10 < x < 30 else (0, 0, 0, 0)), pic)
            made = self.call("make_avatar", pictures=[pic], out=os.path.join(tmp, "me.vwp"), password="secret")
            self.assertFalse(made.get("isError"), made["content"][0]["text"])
            info = self.call("describe_avatar", path=os.path.join(tmp, "me.vwp"), password="secret")
            self.assertTrue(info["structuredContent"]["private"])
            self.assertEqual(info["structuredContent"]["problems"], [])
            wrong = self.call("describe_avatar", path=os.path.join(tmp, "me.vwp"), password="nope")
            self.assertTrue(wrong["isError"])
            opened = self.call("unlock_avatar", path=os.path.join(tmp, "me.vwp"), out=os.path.join(tmp, "me.png2.png"),
                               password="secret")
            self.assertFalse(opened.get("isError"))
            gestures = self.call("list_gestures")["structuredContent"]["gestures"]
            self.assertEqual([g["chat_action"] for g in gestures if g["name"] == "Wave"], ["waves"])
        missing = self.call("describe_world")
        self.assertTrue(missing["isError"])


if __name__ == "__main__":
    unittest.main()
