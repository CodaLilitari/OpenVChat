"""Tests for the V-Chat worlds add-on, run with Blender's Python module (pip install bpy).

    python -m unittest discover -s blender/tests

The round-trip tests import every world.wdb under OPENVCHAT_ORIGINALS, export it
again and compare the two worlds; without that variable they are skipped. The
other tests build worlds from scratch and need nothing else. VCHAT_ADDON can name
a finished zip of the add-on, to be tested instead of this folder's.
"""
import math
import os
import sys
import tempfile
import unittest
import zipfile

try:
    import bpy
    import numpy as np
except ImportError:          # not running under Blender's Python module
    bpy = None

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ORIGINALS = os.environ.get("OPENVCHAT_ORIGINALS")
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "python"))

from vchatfmt import gif, hotlinks, palette, png8, wdb  # noqa: E402

addon = None


def setUpModule():
    global addon, _tmp
    if bpy is None:
        return
    import build_blender_addon
    _tmp = tempfile.TemporaryDirectory()
    package = os.path.join(_tmp.name, "vchat_worlds")
    if os.environ.get("VCHAT_ADDON"):
        with zipfile.ZipFile(os.environ["VCHAT_ADDON"]) as z:
            z.extractall(package)
    else:
        build_blender_addon.assemble(package)
    sys.path.insert(0, _tmp.name)
    import vchat_worlds
    addon = vchat_worlds
    addon.register()


def tearDownModule():
    if addon is not None:
        addon.unregister()


def fresh_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


# ---- comparing two worlds ---------------------------------------------------------------------

def matrix(frame):
    return np.array(frame.transform, np.float64).reshape(4, 4)


def frames_in_order(world):
    """(name, world matrix, frame) for every frame below the root, depth first, as V-Chat walks them."""
    out = []

    def walk(frame, parent):
        m = matrix(frame) @ parent          # Direct3D: row vectors, local times parent
        out.append((frame.name, m, frame))
        for child in frame.children:
            walk(child, m)

    for child in world.root.children:
        walk(child, matrix(world.root))
    return out


def faces_world(frame, m):
    """Each face as (texture, corner positions in world space, corner uvs)."""
    out = []
    for mesh in frame.meshes:
        verts = np.array(mesh.vertices, np.float64).reshape(-1, 3)
        world = np.c_[verts, np.ones(len(verts))] @ m
        for face in mesh.faces:
            tex = mesh.surfaces[face.surface].texture.lower() if face.surface < len(mesh.surfaces) else ""
            out.append((os.path.splitext(tex)[0], world[face.vertices, :3], [mesh.uvs[v] for v in face.vertices]))
    return out


def vector_area(points):
    return 0.5 * np.cross(points, np.roll(points, -1, axis=0)).sum(axis=0)


def summary(frame, m):
    """What the eye sees of a frame's geometry: area and facing per texture, and corners with their uvs."""
    areas, corners = {}, {}
    for tex, pts, uvs in faces_world(frame, m):
        a = areas.setdefault(tex, np.zeros(3))
        a += vector_area(pts)
        rows = np.c_[pts, np.nan_to_num(np.array(uvs, np.float64), nan=1e9)]
        corners.setdefault(tex, []).append(rows)
    return areas, {tex: np.concatenate(rows) for tex, rows in corners.items()}


def unmatched(a, b, tolerance=1e-3):
    """Corners of a (rows of x, y, z, u, v) with no corner of b close by."""
    if len(b) == 0:
        return a
    scale = np.maximum(1.0, np.abs(a[:, :3]).max(axis=1, keepdims=True))
    out = []
    for start in range(0, len(a), 512):
        chunk = a[start:start + 512]
        d_pos = np.abs(chunk[:, None, :3] - b[None, :, :3]).max(axis=2) / scale[start:start + 512]
        d_uv = np.abs(chunk[:, None, 3:] - b[None, :, 3:]).max(axis=2)
        d_uv[chunk[:, 3] == 1e9] = 0.0          # a corner with no real uv (NaN) only has to keep its place
        out += [row for row, ok in zip(chunk, (np.maximum(d_pos, d_uv) <= tolerance).any(axis=1)) if not ok]
    return out


class RoundTrip(unittest.TestCase):
    """Imports shipped worlds and exports them again: the result must show the same world."""

    def worlds(self):
        found = []
        for base, _, files in os.walk(ORIGINALS, followlinks=True):
            found += [os.path.join(base, f) for f in files if f.lower() == "world.wdb"]
        return sorted(found)

    def round_trip(self, path, out):
        fresh_scene()
        result = bpy.ops.import_scene.vchat_world(filepath=path)
        self.assertEqual(result, {"FINISHED"})
        from vchat_worlds import exporter
        report = exporter.export_world(bpy.context, out)
        return wdb.load(path), wdb.load(os.path.join(out, "Data", "world.wdb")), report

    def compare(self, path, a, b, out):
        where = os.path.relpath(path, ORIGINALS)
        self.assertEqual(a.background, b.background, where)
        self.assertAlmostEqual(a.top, b.top, places=3, msg=where)
        self.assertAlmostEqual(a.bottom, b.bottom, places=3, msg=where)
        self.assertEqual(len(a.walls), len(b.walls), where)
        for wa, wb in zip(a.walls, b.walls):
            for x, y in zip((wa.x1, wa.z1, wa.x2, wa.z2), (wb.x1, wb.z1, wb.x2, wb.z2)):
                self.assertLess(abs(x - y), 1e-3 * max(1.0, abs(x)), f"{where}: wall {wa} became {wb}")
        self.assertEqual([l.type for l in a.root.lights], [l.type for l in b.root.lights], where)
        fa, fb = frames_in_order(a), frames_in_order(b)
        self.assertEqual([f[0] for f in fa], [f[0] for f in fb], f"{where}: frame names or order differ")
        split = 0
        for (name, ma, x), (_, mb, y) in zip(fa, fb):
            at = f"{where}, frame {name!r}"
            self.assertTrue(np.allclose(ma, mb, atol=1e-3 * max(1.0, np.abs(ma).max())), f"{at}: moved")
            self.assertEqual([(l.type, l.colour, l.padding) for l in x.lights],
                             [(l.type, l.colour, l.padding) for l in y.lights], f"{at}: lights")
            for la, lb in zip(x.lights, y.lights):
                self.assertTrue(np.allclose((la.constant, la.linear, la.quadratic, la.penumbra, la.umbra),
                                            (lb.constant, lb.linear, lb.quadratic, lb.penumbra, lb.umbra)), at)
            self.assertAlmostEqual(x.rotation_angle, y.rotation_angle, places=5, msg=f"{at}: spin")
            if x.rotation_angle:
                self.assertTrue(np.allclose(x.rotation_axis, y.rotation_axis, atol=1e-6), f"{at}: spin axis")
            self.assertEqual(len(x.meshes) > 0, len(y.meshes) > 0, f"{at}: geometry")
            self.assertEqual([m.quality for m in x.meshes][:1], [m.quality for m in y.meshes][:1], at)
            if not x.meshes:
                continue
            areas_a, corners_a = summary(x, ma)
            areas_b, corners_b = summary(y, mb)
            self.assertEqual(sorted(areas_a), sorted(areas_b), f"{at}: textures")
            for tex in areas_a:
                scale = max(1e-6, float(np.abs(areas_a[tex]).sum()))
                self.assertLess(float(np.abs(areas_a[tex] - areas_b[tex]).sum()), 2e-3 * scale + 1e-4,
                                f"{at}, texture {tex!r}: faces turned or changed size")
            for tex in corners_a:
                missing = unmatched(corners_a[tex], corners_b.get(tex, np.zeros((0, 5))))
                self.assertEqual(len(missing), 0, f"{at}, texture {tex!r}: corners or uvs lost: {missing[:3]}")
            split += sum(len(m.faces) for m in y.meshes) - sum(len(m.faces) for m in x.meshes)
        links_in = os.path.join(os.path.dirname(path), "hotlinks.txt")
        links_out = os.path.join(out, "Data", "hotlinks.txt")
        if os.path.isfile(links_in):
            try:
                original = hotlinks.load(links_in)
            except Exception:
                original = None         # V-Chat drops such a file too
            if original:
                self.assertEqual([vars(l) for l in original], [vars(l) for l in hotlinks.load(links_out)],
                                 f"{where}: hotlinks")
        return split

    def check_textures(self, world, out):
        images = os.path.join(out, "Images")
        for name in world.textures():
            path = os.path.join(images, name)
            if not os.path.isfile(path):
                continue                 # the original was missing too
            with open(path, "rb") as f:
                data = f.read()
            img = gif.read(data) if data[:3] == b"GIF" else png8.read(data)
            self.assertLessEqual(len(img.palette), 256)
            for side in (img.width,):
                self.assertEqual(side & (side - 1), 0, f"{name}: width {side} is not a power of two")
        with open(os.path.join(out, "Data", "world.pal"), "rb") as f:
            self.assertIsNone(palette.client_problem(f.read()))

    @unittest.skipUnless(bpy is not None and ORIGINALS, "needs bpy and OPENVCHAT_ORIGINALS")
    def test_every_world(self):
        worlds = self.worlds()
        self.assertGreater(len(worlds), 0)
        total_split = 0
        for path in worlds:
            with self.subTest(world=os.path.relpath(path, ORIGINALS)), tempfile.TemporaryDirectory() as out:
                a, b, report = self.round_trip(path, out)
                self.assertEqual(b.problems(), [])
                total_split += self.compare(path, a, b, out)
                self.check_textures(b, out)
        print(f"\n{len(worlds)} worlds round-tripped; {total_split} faces were split into triangles")


class Authoring(unittest.TestCase):
    """Builds a small world in Blender and checks what the export writes."""

    @unittest.skipUnless(bpy is not None, "needs bpy")
    def test_new_world(self):
        fresh_scene()
        scene = bpy.context.scene
        # A textured floor, with an image that is not a power of two and has see-through pixels.
        image = bpy.data.images.new("checker", 100, 60, alpha=True)
        px = np.zeros((60, 100, 4), np.float32)
        px[..., 0] = (np.arange(100)[None, :] // 10) % 2
        px[..., 2] = 0.5
        px[..., 3] = 1.0
        px[:10, :10, 3] = 0.0
        image.pixels.foreach_set(px.ravel())
        mat = bpy.data.materials.new("floor")
        mat.use_nodes = True
        tex = mat.node_tree.nodes.new("ShaderNodeTexImage")
        tex.image = image
        bpy.ops.mesh.primitive_plane_add(size=20)
        floor = bpy.context.object
        floor.name = "floor"
        floor.data.materials.append(mat)
        # A spinning cube with one plain colour, and an animated sign.
        bpy.ops.mesh.primitive_cube_add(location=(3, 4, 1))
        cube = bpy.context.object
        cube.name = "statue"
        cube.vchat.spin = 30
        plain = bpy.data.materials.new("red")
        plain.diffuse_color = (1, 0, 0, 1)
        cube.data.materials.append(plain)
        strip = bpy.data.images.new("strip", 64, 200, alpha=False)
        sign_mat = bpy.data.materials.new("sign")
        sign_mat.use_nodes = True
        sign_mat.node_tree.nodes.new("ShaderNodeTexImage").image = strip
        bpy.ops.mesh.primitive_plane_add(size=2, location=(-4, 0, 2), rotation=(math.pi / 2, 0, 0))
        sign = bpy.context.object
        sign.name = "sign"
        sign.data.materials.append(sign_mat)
        sign.vchat.anim_frames = 4
        sign.vchat.anim_period = 25
        sign.vchat.link = "URL"
        sign.vchat.address = "https://example.org/"
        sign.vchat.description = "A sign"
        # A portal people can walk into, and one that is only clicked.
        bpy.ops.mesh.primitive_cube_add(size=1, location=(8, 0, 1))
        door = bpy.context.object
        door.name = "portal01"
        door.vchat.link = "PORTAL"
        door.vchat.server = "irc.example.org"
        door.vchat.channel = "#Lobby"
        door.vchat.walk_in = True
        # Collision: a wall from a plane named the Author way, and walls drawn as loose edges.
        bpy.ops.mesh.primitive_plane_add(size=2, location=(0, 10, 1), rotation=(math.pi / 2, 0, 0))
        bpy.context.object.name = "_CD1"
        mesh = bpy.data.meshes.new("edges")
        mesh.from_pydata([(-10, -10, 0), (10, -10, 0), (10, 10, 0)], [(0, 1), (1, 2)], [])
        edges = bpy.data.objects.new("boundary", mesh)
        edges.vchat.role = "WALLS"
        scene.collection.objects.link(edges)
        bpy.ops.mesh.primitive_plane_add(size=50, location=(0, 0, 7))
        bpy.context.object.name = "_CDYMAX"
        # Cameras: the entry camera, an overview camera, and an ordinary one that is left out.
        for name, role, loc in (("start", "ENTRY", (0, -8, 1.6)), ("view", "OVERVIEW", (0, 0, 30)), ("extra", "AUTO", (1, 1, 1))):
            cam = bpy.data.objects.new(name, bpy.data.cameras.new(name))
            cam.location = loc
            cam.rotation_euler = (math.pi / 2, 0, 0) if role != "OVERVIEW" else (0, 0, 0)
            cam.vchat.role = role
            scene.collection.objects.link(cam)
        bpy.ops.object.light_add(type="SUN", location=(0, 0, 10))
        scene.vchat.use_ambient = True
        scene.vchat.ambient = (0.25, 0.25, 0.25)
        scene.vchat.background = (0.0, 0.5, 1.0)
        about = bpy.data.texts.new("about")
        about.write("A test world.\nSecond line.")
        scene.vchat.about = about
        bpy.context.view_layer.update()

        from vchat_worlds import exporter
        with tempfile.TemporaryDirectory() as out:
            report = exporter.export_world(bpy.context, out)
            world = wdb.load(os.path.join(out, "Data", "world.wdb"))
            self.assertEqual(world.problems(), [])
            names = [f.name for f, _ in world.walk()]
            for name in ("floor", "statue", "anim0425sign", "portal01", "avatar", "camera1"):
                self.assertIn(name, names)
            for name in ("_CD1", "_CDYMAX", "boundary", "extra"):
                self.assertNotIn(name, names)
            self.assertEqual(world.background, 0xFF0080FF)
            self.assertAlmostEqual(world.top, 7.0, places=5)
            self.assertEqual(len(world.walls), 3)
            wall = world.walls[0]
            self.assertEqual(sorted(round(c, 4) for c in (wall.x1, wall.x2)), [-1.0, 1.0])
            self.assertAlmostEqual(wall.z1, 10.0, places=4)
            statue = world.find("statue")
            self.assertEqual(tuple(statue.rotation_axis), (0.0, 1.0, 0.0))
            self.assertAlmostEqual(statue.rotation_angle, 30 * math.pi / 1800, places=6)
            # Blender's (3, 4, 1) is V-Chat's (3, 1, 4): y is up there.
            self.assertTrue(np.allclose(statue.transform[12:15], (3, 1, 4), atol=1e-5))
            self.assertEqual(len(statue.meshes[0].faces), 6)          # the cube's quads stay whole
            self.assertEqual(statue.meshes[0].surfaces[0].colour, 0xFFFF0000)
            avatar = world.find("avatar")
            # The entry camera looks along Blender's +Y, which is V-Chat's +z: the frame's third row.
            self.assertTrue(np.allclose(avatar.transform[8:11], (0, 0, 1), atol=1e-5))
            self.assertTrue(np.allclose(avatar.transform[12:15], (0, 1.6, -8), atol=1e-5))
            self.assertEqual([l.type for l in world.root.lights], [wdb.LIGHT_AMBIENT])
            self.assertEqual(world.root.lights[0].colour, 0xFF404040)
            sun = [f for f, _ in world.walk() if f.lights and f is not world.root]
            self.assertEqual([l.type for l in sun[0].lights], [wdb.LIGHT_DIRECTIONAL])
            links = hotlinks.load(os.path.join(out, "Data", "hotlinks.txt"))
            self.assertEqual({l.object: l.kind for l in links}, {"anim0425sign": hotlinks.WEB_LINK, "portal01": hotlinks.PORTAL})
            self.assertTrue([l for l in links if l.object == "portal01"][0].walk_in)
            with open(os.path.join(out, "Data", "about.txt"), "rb") as f:
                self.assertEqual(f.read(), b"A test world.\r\nSecond line.")
            with open(os.path.join(out, "Data", "world.pal"), "rb") as f:
                self.assertIsNone(palette.client_problem(f.read()))
            checker = gif.load(os.path.join(out, "Images", "checker.gif"))
            self.assertEqual((checker.width, checker.height), (128, 64))
            self.assertIn((0, 255, 0), [tuple(c) for c in checker.palette])
            corner = checker.pixels[(checker.height - 1) * checker.width]             # bottom left
            self.assertEqual(tuple(checker.palette[corner]), (0, 255, 0))            # was see-through
            strip_out = gif.load(os.path.join(out, "Images", "strip.gif"))
            self.assertEqual((strip_out.width, strip_out.height), (64, 4 * 64))       # 4 frames of 50 -> 64
            self.assertTrue(any("left out" in n and "extra" in n for n in report.notes))

    @unittest.skipUnless(bpy is not None, "needs bpy")
    def test_round_trip_of_a_new_world(self):
        """A world written by the exporter comes back the same through the importer."""
        fresh_scene()
        bpy.ops.mesh.primitive_monkey_add(location=(1, 2, 3))
        monkey = bpy.context.object
        monkey.name = "head"
        cam = bpy.data.objects.new("avatar", bpy.data.cameras.new("avatar"))
        cam.location = (0, -5, 1)
        cam.rotation_euler = (math.pi / 2, 0, 0.3)
        bpy.context.scene.collection.objects.link(cam)
        bpy.context.view_layer.update()
        from vchat_worlds import exporter
        with tempfile.TemporaryDirectory() as first, tempfile.TemporaryDirectory() as second:
            exporter.export_world(bpy.context, first)
            fresh_scene()
            bpy.ops.import_scene.vchat_world(filepath=os.path.join(first, "Data", "world.wdb"))
            exporter.export_world(bpy.context, second)
            a = wdb.load(os.path.join(first, "Data", "world.wdb"))
            b = wdb.load(os.path.join(second, "Data", "world.wdb"))
            fa, fb = frames_in_order(a), frames_in_order(b)
            self.assertEqual([f[0] for f in fa], [f[0] for f in fb])
            for (_, ma, x), (_, mb, y) in zip(fa, fb):
                self.assertTrue(np.allclose(ma, mb, atol=1e-5))
                self.assertEqual(sum(len(m.faces) for m in x.meshes), sum(len(m.faces) for m in y.meshes))
                if x.meshes:
                    _, corners_a = summary(x, ma)
                    _, corners_b = summary(y, mb)
                    for tex in corners_a:
                        self.assertEqual(len(unmatched(corners_a[tex], corners_b[tex], 1e-5)), 0)
                        self.assertEqual(len(unmatched(corners_b[tex], corners_a[tex], 1e-5)), 0)


class ScriptingInterface(unittest.TestCase):
    """The api module that agents and scripts use from inside Blender."""

    @unittest.skipUnless(bpy is not None, "needs bpy")
    def test_build_import_edit_export(self):
        from vchat_worlds import api
        from vchatfmt import build
        spec = {"things": [{"kind": "room", "name": "hall", "size": [10, 4, 8]},
                           {"kind": "box", "name": "crate", "at": [2, 0, 1], "size": [1, 1, 1], "surface": "#806040"},
                           {"kind": "portal", "name": "portal01", "at": [0, 0, 3.9], "size": [1.5, 2.5],
                            "server": "irc.example.org", "channel": "#Lobby"}],
                "entry": {"at": [0, -3], "facing": 0}}
        with tempfile.TemporaryDirectory() as tmp:
            build.build_world(spec, os.path.join(tmp, "Built"))
            fresh_scene()
            report = api.import_world(os.path.join(tmp, "Built"))
            self.assertEqual(report["counts"]["missing"], 0)
            scene = api.describe_scene()
            by_name = {o["vchat_name"]: o for o in scene["objects"]}
            self.assertEqual(by_name["avatar"]["role"], "ENTRY")
            self.assertEqual(by_name["portal01"]["portal"]["channel"], "#Lobby")
            # V-Chat's (x, y up, z north) and Blender's (x, y north, z up) agree about where the crate is.
            self.assertEqual(by_name["crate"]["vchat_place"][0], 2.0)
            self.assertEqual(by_name["crate"]["vchat_place"][2], 1.0)
            crate = [o for o in scene["objects"] if o["vchat_name"] == "crate"][0]["object"]
            changed = api.set_object(crate, spin=50, link="url", address="https://example.org/", description="A crate")
            self.assertEqual(changed["link"]["url"], "https://example.org/")
            api.set_world(background="#203040", about="Edited by a script.", ambient=None)
            out = api.export_world(os.path.join(tmp, "Edited"))
            self.assertEqual(out["problems"], [])
            described = api.describe_world(out["folder"])
            self.assertIn("Edited by a script", described["text"])
            self.assertEqual(described["data"]["background"], "#203040")
            self.assertEqual(described["data"]["spinning"], ["crate"])
            self.assertEqual([w["object"] for w in described["data"]["web_links"]], ["crate"])
            with self.assertRaises(ValueError):
                api.set_object(crate, colour="red")

    @unittest.skipUnless(bpy is not None, "needs bpy")
    def test_a_world_in_russian(self):
        """In, and out again: names, texts, textures, and a channel whose bytes are an address."""
        from vchat_worlds import api
        from vchatfmt import build, image, worldfolder
        with tempfile.TemporaryDirectory() as tmp:
            picture = os.path.join(tmp, "Звёзды.png")
            with open(picture, "wb") as f:
                f.write(image.to_png(image.Image.blank(32, 32, (20, 30, 90, 255))))
            first = os.path.join(tmp, "Обсерватория")
            build.build_world({"about": "Звёзды над крышей.\nЗаходи 🖤", "textures": {"небо": picture}, "things": [
                {"kind": "room", "name": "Зал", "size": [10, 4, 8], "ceiling": "небо"},
                {"kind": "box", "name": "Стол 🖤", "at": [2, 0, 1], "size": [1, 1, 1],
                 "link": {"url": "https://example.org/", "description": "Карта звёзд"}},
                {"kind": "portal", "name": "portal01", "at": [0, 0, 3.9], "size": [1.5, 2.5],
                 "server": "irc.example.org", "channel": "#Лобби", "description": "В лобби"}]}, first)
            links = os.path.join(first, "Data", "hotlinks.txt")
            old_channel = "#Лобби".encode("cp1251")
            with open(links, "rb") as f:
                text = f.read()
            with open(links, "wb") as f:
                f.write(text.replace("#Лобби".encode(), old_channel))
            fresh_scene()
            self.assertEqual(api.import_world(first)["counts"]["missing"], 0)
            names = {o["vchat_name"] for o in api.describe_scene()["objects"]}
            self.assertLessEqual({"Зал", "Стол 🖤", "portal01"}, names)
            second = api.export_world(os.path.join(tmp, "Вторая"))
            self.assertEqual(second["problems"], [])
            a, b = worldfolder.open_world(first), worldfolder.open_world(second["folder"])
            self.assertEqual(b.about, "Звёзды над крышей.\nЗаходи 🖤")
            self.assertEqual([f.name for f, _, _ in a.frames()], [f.name for f, _, _ in b.frames()])
            self.assertEqual({(l.object, l.channel, l.description) for l in a.links}, {(l.object, l.channel, l.description) for l in b.links})
            self.assertEqual([l.spelled_channel() for l in b.links if l.channel], [old_channel])
            self.assertEqual(a.world.textures(), b.world.textures())
            for name in b.world.textures():
                self.assertTrue(os.path.isfile(os.path.join(second["folder"], "Images", name)), name)


if __name__ == "__main__":
    unittest.main()
