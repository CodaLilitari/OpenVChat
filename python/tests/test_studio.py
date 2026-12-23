"""Studio file round-trips and display-optional desktop checks. No original files needed."""
import contextlib
import io
import json
import math
import runpy
import sys
import tempfile
import time
import unittest
from pathlib import Path
from dataclasses import replace
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
from vchatfmt import avatar, image, originals, palette, studio, worldfolder


class StudioTests(unittest.TestCase):
    def test_setup_scan_explicit_root_does_not_report_old_install(self):
        setup = runpy.run_path(str(ROOT / "tools/vchat_setup_gui.py"))
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            cfg = root / "openvchat.ini"
            old = root / "old"
            old.mkdir()
            (old / "vchat20.exe").write_bytes(b"scan fixture")
            originals.save_configured_paths(old, old, cfg)
            new = root / "new"
            args = ["--scan", "--root", str(new), "--config", str(cfg), "--json"]
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(setup["main"](args), 1)
            self.assertFalse(json.loads(out.getvalue())["configured"])
            new.mkdir()
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(setup["main"](args), 0)
            report = json.loads(out.getvalue())
            binary = next(item for item in report["binaries"] if item["name"] == "vchat20.exe")
            self.assertEqual(binary["status"], "missing")

    def test_plan_round_trip_and_validation(self):
        plan = studio.make_plan("Moon Hall", "Midnight", True, studio.START)
        self.assertEqual(studio.read_plan(json.loads(json.dumps(plan))), studio.START)
        for name in ["", ".", "../other", "C:/test", "A ", " A", "-A", "COM3", "com³", "AVa.tar", "A" * 41, "A\nB", "A\u202eB"]:
            with self.subTest(name=name), self.assertRaises(ValueError):
                studio.read_plan(dict(plan, name=name))
        for name in ["Лунный зал", "Наш дом 🖤", "Café-1", "हिन्दी", "月の間", "Ship 👩‍🚀"]:
            with self.subTest(name=name):
                studio.read_plan(dict(plan, name=name))
        for obj in [[4, 8, "Spire"], [9, 0, "Arch"], [0, True, "Block"], [0, 0, "Unknown"],
                    [2, 2, "Column"]]:
            with self.subTest(obj=obj), self.assertRaises(ValueError):
                studio.read_plan(dict(plan, objects=[*plan["objects"], obj]))

    def test_export_reopen_check_and_protect_existing_files(self):
        with tempfile.TemporaryDirectory() as td:
            plan = studio.make_plan("Moon Hall", "Courtyard", True, studio.START)
            path, png, report, problems = studio.export_world(td, plan)
            self.assertFalse(problems)
            self.assertIn("Moon Hall", report)
            self.assertEqual(path, Path(td).resolve() / "Moon Hall" / "Data" / "world.wdb")
            picture = image.read(png)
            self.assertEqual(max(picture.width, picture.height), 768)
            folder = path.parent.parent
            self.assertEqual(json.loads((folder / "studio.json").read_text()), plan)
            self.assertTrue((folder / "Sounds/sound.htm").is_file())
            colors = palette.load(folder / "Data/world.pal").colours       # Classic shows no others
            for shape in set(studio.START.values()):
                tint = studio.THEMES["Courtyard"][2 + list(studio.SHAPES).index(shape)]
                self.assertIn(tuple(bytes.fromhex(tint[1:])), colors, shape)
            world = worldfolder.open_world(path)
            self.assertEqual(world.describe()["entry"]["position"], [0, 1.6, -8])
            self.assertEqual(world.describe()["counts"]["objects"], 1 + len(studio.START))
            with self.assertRaises(FileExistsError):
                studio.export_world(td, plan)
            (folder / "Images/wood.gif").unlink()
            self.assertIn("texture wood.gif is missing", studio.inspect(path)[3])

    def test_freeform_round_trip_and_exported_geometry(self):
        base = studio.make_plan("Legacy", "Gallery", False, studio.START)
        legacy = studio.read_objects(base)
        self.assertEqual(len(legacy), len(studio.START))
        self.assertEqual((legacy[0].x, legacy[0].z), tuple(studio.position((1, 6))))
        obj = studio.Placement("Block", -.54, -3.2, .65, .65, .65, y=1.95, turn=38,
                               color="#47efb6", solid=False)
        arch = studio.Placement("Arch", 2.5, .15, 3.1, 3.4, 1.15, turn=-23.5)
        plan = studio.free_plan("Tidal Garden", "Gallery", False, [obj, arch])
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "garden.json"
            studio.save_plan(path, plan)
            with self.assertRaises(FileExistsError):
                studio.save_plan(path, base)
            saved = json.loads(path.read_text())
            self.assertEqual(studio.read_objects(saved), [obj, arch])
            wdb = studio.export_world(td, saved)[0]
            copied = json.loads((wdb.parent.parent / "studio.json").read_text())
            self.assertEqual(copied, plan)
            world = worldfolder.open_world(wdb)
            self.assertEqual(world.check(), [])
            self.assertEqual(len(world.world.walls), 12)  # four room walls and two arch columns
            box, frame = world.world.root.children[-2:]
            self.assertEqual(box.meshes[0].surfaces[0].colour, 0xff47efb6)
            for a, b in zip(box.transform[12:15], [obj.x, obj.y, obj.z]):
                self.assertAlmostEqual(a, b, places=5)
            self.assertAlmostEqual(box.transform[0], math.cos(math.radians(obj.turn)), places=6)
            self.assertAlmostEqual(frame.transform[8], math.sin(math.radians(arch.turn)), places=6)
            self.assertAlmostEqual(max(v[1] for v in frame.meshes[0].vertices), arch.height, places=5)

    def test_invalid_freeform_placement(self):
        box = studio.Placement.new("Block", 0, 0)
        for bad in (dict(x=8.2, turn=45), dict(z=-8), dict(y=4), dict(y=-1),
                    dict(turn=float("nan")), dict(x=float("inf")), dict(height=.01),
                    dict(width=True), dict(color="url(...)"), dict(kind="Unknown"),
                    dict(kind="Arch", width=5), dict(kind="Column", depth=2)):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                studio.read_objects(studio.free_plan("Demo", "Gallery", False, [replace(box, **bad)]))

    def test_frame_mirror_copy_replace_and_readback(self):
        png, original = studio.make_avatar(studio.CHARACTER_COLORS, "orb")
        i = avatar.WAVE_A
        flipped, frames = studio.edit_frame(png, i)
        self.assertNotEqual(frames[i], original[i])
        self.assertEqual(studio.edit_frame(flipped, i)[1], original)
        _, copied = studio.edit_frame(png, i, source=avatar.HAPPY)
        self.assertEqual(copied[i], original[avatar.HAPPY])
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "custom.png"
            image.save_png(image.Image.blank(64, 32, (192, 21, 76, 255)), path)
            result, frames = studio.edit_frame(png, i, path=path)
            self.assertEqual(avatar.read(result).problems(), [])
            self.assertEqual(frames[:i] + frames[i+1:], original[:i] + original[i+1:])
            palette = avatar.read(result).image.palette
            chosen = min((c for c in palette if c != avatar.TRANSPARENT),
                         key=lambda c: sum((a-b)**2 for a, b in zip(c, (192, 21, 76))))
            self.assertEqual(image.read(frames[i]).pixel(25, 100), (*chosen, 255))
            self.assertEqual(image.read(frames[i]).pixel(25, 12)[3], 0)
            path.write_bytes(png)
            with self.assertRaises(ValueError):
                studio.edit_frame(result, i, path=path)

    def test_failed_world_is_not_published(self):
        with tempfile.TemporaryDirectory() as td:
            plan = studio.make_plan("Room", "Gallery", False, {})
            with patch.object(studio.build, "build_world", side_effect=OSError("Full disk")):
                with self.assertRaisesRegex(OSError, "Full disk"):
                    studio.export_world(td, plan)
            self.assertEqual(list(Path(td).iterdir()), [])

    def test_avatar_preview_matches_saved_palette_and_frames(self):
        with tempfile.TemporaryDirectory() as td:
            png, frames = studio.make_avatar({"cloak": "#aabbee"}, "orb")
            path = Path(td) / "avatar.png"
            studio.save_png(path, png)
            with self.assertRaises(FileExistsError):
                studio.save_png(path, b"new")
            result = avatar.load(path)
            self.assertFalse(result.problems())
            self.assertEqual(len(frames), 20)
            self.assertNotEqual(frames[avatar.WAVE_A], frames[avatar.WAVE_B])
            for n, frame in enumerate(frames):
                self.assertEqual(image.read(frame), image.from_indexed(result.frame(n), key_green=True))

    def test_static_picture_and_transparent_picture(self):
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "small.png"
            image.save_png(image.Image.blank(4, 4, (0, 255, 0, 255)), path)
            with self.assertRaisesRegex(ValueError, "transparent"):
                studio.make_avatar({}, "none", path)
            image.save_png(image.Image.blank(4, 4, (16, 32, 64, 255)), path)
            png, frames = studio.make_avatar({}, "none", path)
            self.assertEqual(len(set(frames)), 1)
            self.assertFalse(avatar.read(png).problems())
            image.save_png(image.Image.blank(4, 4, (192, 21, 76, 255)), path)
            _, replaced = studio.edit_frame(png, 0, path=path)
            self.assertEqual(image.read(replaced[0]).pixel(25, 100), (192, 21, 76, 255))

    def test_avatar_project_preserves_hand_edits_without_source_picture(self):
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "character.avatar.json"
            picture = Path(td) / "patch.png"
            colors = dict(studio.CHARACTER_COLORS, cloak="#006b67")
            png, _ = studio.make_avatar(colors, "orb")
            image.save_png(image.Image.blank(32, 16, (192, 21, 76, 255)), picture)
            edited, _ = studio.edit_frame(png, avatar.WAVE_B, path=picture)
            project = studio.AvatarProject(edited, colors, "orb", "edited", avatar.WAVE_B, 3)
            project.save(path)
            picture.unlink()
            with self.assertRaises(FileExistsError):
                project.save(path)
            self.assertEqual(studio.AvatarProject.load(path), project)
            raw = json.loads(path.read_text())
            for bad in (dict(frame=True), dict(frame=20), dict(gesture=-1), dict(kind="other"),
                        dict(accessory=[]), dict(studio_avatar=True), dict(pixels="AA=="),
                        dict(palette=[[0, 255, 0]]), dict(colors=dict(colors, skin="#00ff00"))):
                path.write_text(json.dumps(dict(raw, **bad)))
                with self.subTest(bad=bad), self.assertRaises(ValueError):
                    studio.AvatarProject.load(path)
            path.write_bytes(b" " * 524289)
            with self.assertRaisesRegex(ValueError, "too large"):
                studio.AvatarProject.load(path)


class PosePaintTests(unittest.TestCase):
    def test_keep_edits_preserves_ink_erasures_and_replacements_across_costume_changes(self):
        colors = dict(studio.CHARACTER_COLORS)
        png, _ = studio.make_avatar(colors, "orb")
        project = studio.AvatarProject(png, colors, "orb", "character", avatar.WAVE_B, 3)
        paint = studio.PosePaint(png, project.frame)
        ink = (255, 255, 255)
        paint.begin(1, 3, ink)
        paint.begin(64, 74, None)
        painted, _ = paint.result()
        project = project.edited(painted)
        self.assertEqual(sum(project.protected), 2)
        # Earlier projects only recorded the final indexed strip.
        legacy = replace(project, protected=None)
        self.assertEqual(legacy.edit_mask(), project.protected)
        new_colors = dict(colors, cloak="#994b16", trim="#452289")
        _, updated = studio.update_costume(legacy, new_colors, "lantern")
        self.assertEqual(updated.protected, project.protected)
        result = studio.PosePaint(updated.png, project.frame)
        self.assertEqual(result.sample(1, 3), paint.sample(1, 3))
        self.assertIsNone(result.sample(64, 74))
        self.assertNotEqual(avatar.read(updated.png).frame(0).pixels, avatar.read(png).frame(0).pixels)
        # A replacement, mirror or copy protects the entire destination frame.
        index = avatar.WAVE_A
        mirror = studio.edit_frame(updated.png, index)[0]
        updated = replace(updated, frame=index).edited(mirror, whole_frame=True)
        self.assertEqual(sum(updated.protected), 2 + avatar.FRAME_SIZE ** 2)
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "edited.json"
            updated.save(path)
            reopened = studio.AvatarProject.load(path)
            self.assertEqual(updated, reopened)
            raw = json.loads(path.read_text())
            for bad in ("AA==", [], None):
                path.write_text(json.dumps(dict(raw, protected=bad)))
                with self.assertRaises(ValueError):
                    studio.AvatarProject.load(path)
            _, changed = studio.update_costume(reopened, colors, "none")
            self.assertEqual(changed.protected, updated.protected)
            before, after = avatar.read(updated.png).image, avatar.read(changed.png).image
            self.assertTrue(all(before.palette[a] == after.palette[b]
                                for a, b, keep in zip(before.pixels, after.pixels, changed.protected) if keep))

    def test_nonstarter_cannot_silently_be_rebuilt(self):
        png = self.strip()
        imported = studio.AvatarProject(png, studio.CHARACTER_COLORS, "none", "picture", 0, 0)
        self.assertEqual(imported.edited(png), imported)
        with self.assertRaisesRegex(ValueError, "starter pose"):
            studio.update_costume(imported, studio.CHARACTER_COLORS, "orb")
        legacy = replace(imported, kind="edited")
        with self.assertRaisesRegex(ValueError, "starter pose"):
            studio.update_costume(legacy, studio.CHARACTER_COLORS, "orb")

    def strip(self, palette=None):
        colors = palette or [avatar.TRANSPARENT, (20, 25, 40)]
        pixels = bytearray(avatar.WIDTH * avatar.HEIGHT)
        pixels[:len(colors)] = bytes(range(len(colors)))
        return avatar.to_png(avatar.Avatar(avatar.IndexedImage(avatar.WIDTH, avatar.HEIGHT, pixels, colors)))

    def test_continuous_stroke_undo_erase_and_clipping(self):
        brush = studio.PosePaint(self.strip(), avatar.WAVE_B)
        ink = (250, 240, 130)
        brush.begin(0, 0, ink, 3)
        brush.extend(127, 127)
        brush.finish()
        self.assertEqual(len(brush.history), 1)
        self.assertTrue(all(brush.sample(i, i) == ink for i in range(128)))
        self.assertIsNone(brush.sample(127, 0))
        self.assertIsNone(brush.sample(0, 127))
        brush.undo()
        self.assertEqual(brush.snapshot(), brush.initial)
        brush.undo(redo=True)
        brush.begin(62, 62, None)
        brush.finish()
        self.assertIsNone(brush.sample(62, 62))
        self.assertEqual(brush.sample(61, 61), ink)
        brush.undo()
        brush.begin(4, 29, ink)
        brush.extend(-1, 28)
        brush.extend(100, 29)
        brush.finish()
        self.assertFalse(brush.future)
        self.assertIsNone(brush.sample(55, 29))
        with self.assertRaises(ValueError):
            brush.begin(0, 0, avatar.TRANSPARENT)
        with self.assertRaises(ValueError):
            brush.begin(1, -1, ink)

    def test_fill_respects_edges_and_undo_restores_palette(self):
        brush = studio.PosePaint(self.strip(), avatar.HAPPY)
        border, blue = (250, 240, 130), (20, 92, 115)
        brush.begin(40, 0, border)
        brush.extend(40, 127)
        brush.finish()
        divider = brush.snapshot()
        brush.begin(0, 10, blue, fill=True)
        self.assertEqual(brush.sample(39, 127), blue)
        self.assertEqual(brush.sample(40, 50), border)
        self.assertIsNone(brush.sample(127, 9))
        brush.begin(30, 10, blue, fill=True)
        self.assertEqual(len(brush.history), 2)
        brush.undo()
        self.assertEqual(brush.snapshot(), divider)
        brush.undo(redo=True)
        self.assertEqual(brush.sample(2, 77), blue)

    def test_full_palette_protects_all_other_poses(self):
        palette = [avatar.TRANSPARENT] + [(n, 2, 3) for n in range(255)]
        png = self.strip(palette)
        brush = studio.PosePaint(png, avatar.WAVE_B)
        requested = (3, 252, 1)
        brush.begin(5, 10, requested)
        brush.finish()
        self.assertEqual(brush.sample(5, 10), (3, 2, 3))
        result, _ = brush.result()
        before, after = avatar.read(png), avatar.read(result)
        self.assertEqual(before.image.palette, after.image.palette)
        self.assertEqual([i for i in range(20) if before.frame(i) != after.frame(i)], [avatar.WAVE_B])
        self.assertEqual(after.frame(avatar.WAVE_B).row(10)[5], 4)
        # A vacant slot in an otherwise full palette is safe to reuse.
        before.image.pixels[11] = 0
        brush = studio.PosePaint(avatar.to_png(before), avatar.WAVE_B)
        self.assertEqual(brush.resolve(requested), (11, requested))


class DesktopTests(unittest.TestCase):
    def setUp(self):
        try:
            import tkinter as tk
        except ImportError:
            self.skipTest("Tk unavailable")
        try:
            self.root = tk.Tk()
        except tk.TclError:
            self.skipTest("No windowing display available")
        self.root.withdraw()
        self.addCleanup(self.root.destroy)

    def test_avatar_pending_changes_history_and_project_controls(self):
        m = runpy.run_path(str(ROOT / "tools/vchat_studio.pyw"))
        app = m["Studio"](self.root)
        self.addCleanup(app.worker.shutdown)
        app.run = lambda message, operation, done: done(operation())
        a = app.avatar
        a.generate()
        original = a.png
        a.accessory.set("Orb")
        with patch.object(m["colorchooser"], "askcolor", return_value=(None, "#1b7945")):
            a.choose("cloak", a.chips["cloak"])
        self.assertTrue(a.save_btn.instate(["disabled"]))
        self.assertTrue(a.project_btn.instate(["disabled"]))
        with patch.object(m["messagebox"], "askyesno", return_value=False):
            self.assertFalse(a.may_discard())
        a.generate()
        custom = a.png
        self.assertNotEqual(original, custom)
        a.undo_btn.invoke()
        self.assertEqual((a.png, a.colors, a.accessory.get()), (original, studio.CHARACTER_COLORS, "Lantern"))
        a.redo_btn.invoke()
        self.assertEqual((a.png, a.chips["cloak"].cget("bg"), a.accessory.get()), (custom, "#1b7945", "Orb"))
        a.show(avatar.WAVE_B)
        a.edit()
        edited = a.png
        with tempfile.TemporaryDirectory() as td:
            path = str(Path(td) / "costume.avatar.json")
            with patch.object(m["filedialog"], "asksaveasfilename", return_value=path):
                a.project_btn.invoke()
            a.undo_btn.invoke()
            self.assertEqual(a.png, custom)
            with patch.object(m["filedialog"], "askopenfilename", return_value=path), \
                    patch.object(m["messagebox"], "askyesno", return_value=True):
                a.open_btn.invoke()
            self.assertEqual((a.png, a.frame_choice.current()), (edited, avatar.WAVE_B))
            self.assertTrue(a.may_discard())
            a.accessory.set("None")
            a.pending()
            with patch.object(m["messagebox"], "askyesno", return_value=False):
                a.generate()
            a.undo_btn.invoke()
            self.assertEqual((a.png, a.accessory.get()), (edited, "Orb"))
            self.assertTrue(a.save_btn.instate(["!disabled"]))

    def test_avatar_project_changes_remain_unsaved_after_png_export(self):
        m = runpy.run_path(str(ROOT / "tools/vchat_studio.pyw"))
        app = m["Studio"](self.root)
        self.addCleanup(app.worker.shutdown)
        app.run = lambda message, operation, done: done(operation())
        a = app.avatar
        a.generate()
        a.show(avatar.WAVE_B)
        a.edit()
        before = a.snapshot()
        self.assertIn("Unsaved", a.source.cget("text"))
        a.accessory.set("Orb")
        a.pending()
        self.assertEqual(a.create_btn.cget("text"), "Keep edits")
        with patch.object(m["messagebox"], "askyesno", return_value=False):
            a.reset_btn.invoke()
            self.assertEqual(a.png, before.png)
        a.create_btn.invoke()
        changed = a.snapshot()
        self.assertEqual((changed.accessory, changed.frame), ("orb", avatar.WAVE_B))
        self.assertNotEqual(before.png, changed.png)
        a.undo_btn.invoke()
        self.assertEqual(a.snapshot(), before)
        a.redo_btn.invoke()
        self.assertEqual(a.snapshot(), changed)
        with tempfile.TemporaryDirectory() as td:
            png = str(Path(td) / "art.png")
            project = str(Path(td) / "out.avatar.json")
            with patch.object(m["filedialog"], "asksaveasfilename", return_value=png):
                a.save_btn.invoke()
            self.assertEqual(Path(png).read_bytes(), changed.png)
            with patch.object(m["messagebox"], "askyesno", return_value=False) as ask, \
                    patch.object(m["filedialog"], "askopenfilename", return_value=png):
                self.assertFalse(a.may_discard())
                a.import_btn.invoke()
                a.open_btn.invoke()
                self.assertEqual(ask.call_count, 3)
                self.assertEqual(a.snapshot(), changed)
            with patch.object(m["filedialog"], "asksaveasfilename", return_value=project):
                a.project_btn.invoke()
            self.assertTrue(a.may_discard())
            self.assertNotIn("Unsaved", a.source.cget("text"))
            self.assertEqual(studio.AvatarProject.load(project), changed)

    def test_pose_window_apply_history_cancel_and_project_export(self):
        m = runpy.run_path(str(ROOT / "tools/vchat_studio.pyw"))
        app = m["Studio"](self.root)
        self.addCleanup(app.worker.shutdown)
        app.run = lambda message, operation, done: done(operation())
        editor = app.avatar
        editor.generate()
        editor.show(avatar.WAVE_B)
        initial = editor.png
        # The hidden root has no window manager focus during automated tests.
        with patch.object(m["tk"].Toplevel, "grab_set"):
            editor.paint_btn.invoke()
            win = editor.painting
            x, y = win.origin
            event = SimpleNamespace(x=x + 11*win.scale, y=y + 10*win.scale)
            win.press(event)
            win.release(event)
            self.root.update_idletasks()
            self.assertEqual(win.paint.sample(11, 10), win.color)
            self.assertEqual(editor.png, initial)
            win.undo_btn.invoke()
            self.root.update_idletasks()
            self.assertTrue(win.apply_btn.instate(["disabled"]))
            win.redo_btn.invoke()
            self.root.update_idletasks()
            win.apply_btn.invoke()
            edited = editor.png
            self.assertNotEqual(initial, edited)
            editor.undo()
            self.assertEqual(editor.png, initial)
            editor.redo_edit()
            self.assertEqual(editor.png, edited)
            with tempfile.TemporaryDirectory() as td:
                p = Path(td) / "painted.avatar.json"
                editor.snapshot().save(p)
                self.assertEqual(studio.AvatarProject.load(p).png, edited)
            editor.paint_btn.invoke()
            win = editor.painting
            win.paint.begin(0, 0, win.color)
            with patch.object(m["messagebox"], "askyesno", return_value=True):
                win.cancel()
            self.assertIsNone(editor.painting)
            self.assertEqual(editor.png, edited)

    def test_studio_controls_and_isolated_preview(self):
        m = runpy.run_path(str(ROOT / "tools/vchat_studio.pyw"))
        app = m["Studio"](self.root)
        self.addCleanup(app.worker.shutdown)
        self.assertEqual(len(app.tabs.tabs()), 3)
        d = app.designer
        initial = d.plan()
        d.brush.set("Block")
        d.paint()
        self.assertEqual(len(d.objects), 1 + len(studio.START))
        d.undo()
        self.assertEqual(d.plan(), initial)
        d.cursor = studio.position(studio.ENTRY)
        d.paint()
        self.assertEqual(d.plan(), initial)
        d.redo_edit()
        self.assertIsNotNone(d.selected)
        with patch.object(d, "bounds", return_value=(200, 200, 20)):
            d.draw()
            d.click(SimpleNamespace(x=200, y=200))
            d.motion(SimpleNamespace(x=225, y=245))
            d.release(None)
        self.assertEqual((d.objects[-1].x, d.objects[-1].z), (1.25, -2.25))
        for key, value in (("turn", "37.5"), ("y", "1.35")):
            d.fields[key].delete(0, "end")
            d.fields[key].insert(0, value)
        d.apply()
        self.assertEqual((d.objects[-1].turn, d.objects[-1].y), (37.5, 1.35))
        d.duplicate()
        self.assertEqual(len(d.objects), len(studio.START)+2)
        d.delete()
        self.assertEqual(len(d.objects), len(studio.START)+1)
        with tempfile.TemporaryDirectory() as td:
            plan_file = str(Path(td) / "test.json")
            with patch.object(m["filedialog"], "asksaveasfilename", return_value=plan_file):
                d.save()
            self.assertTrue(Path(plan_file).is_file())
            saved = d.plan()
            d.commit([], None)
            with patch.object(m["filedialog"], "askopenfilename", return_value=plan_file), \
                    patch.object(m["messagebox"], "askyesno", return_value=True):
                d.load()
            self.assertEqual(d.plan(), saved)
            world = Path(td) / "Data/world.wdb"
            world.parent.mkdir()
            world.touch()
            app.inspector.path.set(str(world))
            with patch.object(m["subprocess"], "Popen") as launch, \
                    patch.object(m["filedialog"], "askopenfilename", return_value="client"), \
                    patch.object(originals, "default_config_path", return_value=Path(td) / "openvchat.ini"):
                app.inspector.launch()
            args = launch.call_args[0][0]
            self.assertEqual(args[args.index("--server") + 1], "")
            self.assertEqual(args[args.index("--world") + 1], str(world))
            self.assertEqual(Path(args[args.index("--config") + 1]).name, "studio-preview.ini")

    def test_asset_setup_reports_deferred_import_failure_and_blocks_bad_launch(self):
        import tkinter as tk
        from tkinter import ttk, filedialog, messagebox

        m = runpy.run_path(str(ROOT / "tools/vchat_setup_gui.py"))
        root = self.root
        def buttons(frame):
            for widget in frame.winfo_children():
                if isinstance(widget, ttk.Button):
                    yield widget
                yield from buttons(widget)

        def drive():
            controls = {b.cget("text"): b for b in buttons(root)}
            controls["Launch OpenVChat Client"].invoke()
            launch.assert_not_called()
            choose = controls["Use Existing Folder..."]
            choose.invoke()
            deadline = time.monotonic() + 3
            while not errors.called and time.monotonic() < deadline:
                root.update()
                time.sleep(.01)
            errors.assert_called_once_with("Import Failed", "Folder inaccessible")
            self.assertTrue(choose.instate(["!disabled"]))

        m["run_gui"].__globals__["_find_nearby_client"] = lambda: Path("test.exe")
        with patch.object(tk, "Tk", return_value=root), patch.object(root, "mainloop", side_effect=drive), \
                patch.object(originals, "get_configured_root", return_value=None), \
                patch.object(originals, "get_configured_binaries_dir", return_value=None), \
                patch.object(originals, "import_from_source", side_effect=OSError("Folder inaccessible")), \
                patch.object(filedialog, "askdirectory", return_value="example"), \
                patch.object(messagebox, "showwarning"), patch.object(messagebox, "showerror") as errors, \
                patch.object(m["subprocess"], "Popen") as launch:
            m["run_gui"]()


if __name__ == "__main__":
    unittest.main()
