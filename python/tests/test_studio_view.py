"""3D camera, pixel picking, mesh export and display-optional editing tests."""

from dataclasses import replace
import json
from pathlib import Path
import runpy
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "python"))
from vchatfmt import studio, studio_view, worldfolder


class ViewTests(unittest.TestCase):
    def test_world_axis_drag(self):
        obj = replace(studio.Placement.new("Block", 2.75, -3.25), y=1, height=.65, turn=30)
        for yaw, tilt in ((0, 12), (37, 33), (90, 75), (180, 45), (270, 20), (359, 32)):
            cam = studio_view.Camera(504, 368, yaw, tilt, 1.4, (31, -11))
            for axis in "XYZ":
                unit = [int(axis == name) for name in "XYZ"]
                ox, oy, _ = cam.project(0, 0, 0)
                u, v, _ = cam.project(*unit)
                dx, dy = u-ox, v-oy
                # A perpendicular offset must not move the object off the axis.
                for step in (-.75, 0., 1.25):
                    self.assertEqual(cam.move(obj, axis, step*dx-2*dy, step*dy+2*dx),
                                     replace(obj, **{axis.lower():getattr(obj, axis.lower())+step}))
            x, z = 1.35, -.35
            dx, dy, _ = cam.project(x, 0, z)
            self.assertEqual(cam.move(obj, "Free", dx-ox, dy-oy), replace(obj, x=4.1, z=-3.6))

    def test_drag_snaps_only_the_unlocked_coordinate(self):
        obj = replace(studio.Placement.new("Block", 2.125, -3.125), y=.35, height=1)
        cam = studio_view.Camera(420, 383, 27, 33)
        for axis, direction, target in (("X", (1.4, 0, 0), replace(obj, x=4)),
                                        ("Z", (0, 0, -1), replace(obj, z=-4)),
                                        ("Y", (0, .9, 0), replace(obj, y=1.25))):
            ox, oy, _ = cam.project(0, 0, 0)
            u, v, _ = cam.project(*direction)
            self.assertEqual(cam.move(obj, axis, u-ox, v-oy, True), target)
            self.assertEqual(cam.move(obj, axis, 0, 0, True), obj)
        self.assertEqual(cam.move(obj, "Y", 10, -800), replace(obj, y=3.5))
        self.assertEqual(cam.move(obj, "Y", 0, 800), replace(obj, y=0))

    def test_lock_switch_cancel_and_undo(self):
        try:
            import tkinter as tk
            root = tk.Tk()
        except ImportError:
            self.skipTest("Tk unavailable")
        except tk.TclError:
            self.skipTest("No display available")
        root.withdraw()
        self.addCleanup(root.destroy)
        app = runpy.run_path(str(ROOT / "tools/vchat_studio.pyw"))["Studio"](root)
        self.addCleanup(app.worker.shutdown)
        d = app.designer
        d.spatial_btn.invoke()
        block = studio.Placement.new("Block", 6, -4)
        idx = d.objects.index(block)
        u, v, _ = d.view.camera.project(block.x, block.height/2, block.z)
        start = SimpleNamespace(x=round(u), y=round(v))
        end = SimpleNamespace(x=start.x-20, y=start.y-18)
        key = lambda name: d.key(SimpleNamespace(keysym=name, state=0))
        d.click(start)
        d.motion(end)
        free = d.candidate
        key("x")
        self.assertEqual(d.candidate.z, block.z)
        self.assertLess(d.candidate.x, block.x)
        key("Y")
        self.assertGreater(d.candidate.y, block.y)
        self.assertEqual(d.candidate.x, block.x)
        key("y")
        self.assertEqual(d.candidate, free)
        key("Escape")
        d.release(end)
        self.assertEqual(d.selected, idx)
        self.assertEqual(d.selected_object(), block)
        self.assertFalse(d.history)
        d.axis_buttons["Y"].invoke()
        d.click(start)
        d.motion(end)
        lifted = d.candidate
        d.release(end)
        self.assertGreater(lifted.y, block.y)
        self.assertEqual(d.selected_object(), lifted)
        self.assertEqual(len(d.history), 1)
        d.undo()
        self.assertEqual(d.selected_object(), block)
        d.redo_edit()
        self.assertEqual(d.selected_object(), lifted)
        a, b = d.handles["Turn"]
        d.click(SimpleNamespace(x=a, y=b))
        d.motion(SimpleNamespace(x=a+40, y=b))
        key("Escape")
        d.release(None)
        self.assertEqual(d.selected_object(), lifted)
        self.assertEqual(len(d.history), 1)

    def test_orbit_holds_zoomed_selected_block_in_moon_hall(self):
        objects = [studio.Placement.new(kind, *studio.position(cell)) for cell, kind in studio.START.items()]
        block = studio.Placement.new("Block", 6, -4)
        index = objects.index(block)
        zoom = 1.15**8
        pan = ((265-210)*(1-zoom), (267-383/2)*(1-zoom))
        initial = studio_view.Camera(420, 383, 27, 33, zoom, pan)
        pivot = (block.x, block.y+block.height/2, block.z)
        u, v, _ = initial.project(*pivot)
        # Without compensation a 60 px right-button drag puts the block beyond the canvas.
        lost = studio_view.Camera(420, 383, 357, 33, zoom, pan)
        self.assertNotIn(index, studio_view.View(lost, objects, "Midnight", index).indices)
        offset = initial.orbit_pan(block, 357, 33)
        fixed = studio_view.Camera(420, 383, 357, 33, zoom, offset)
        x, y, _ = fixed.project(*pivot)
        self.assertAlmostEqual(x, u)
        self.assertAlmostEqual(y, v)
        self.assertEqual(studio_view.View(fixed, objects, "Midnight", index).pick(x, y), index)

    def test_orbit_preserves_elevated_midpoint_through_tilt_and_full_turn(self):
        obj = replace(studio.Placement.new("Block", -4, 3.2), y=2.5, height=.7)
        pivot = (obj.x, obj.y+obj.height/2, obj.z)
        initial = studio_view.Camera(512, 360, 27, 33, 2.5, (97, 44))
        for bearing, elevation in ((90, 12), (225, 75), (359, 60), (0, 33), (27, 33)):
            pan = initial.orbit_pan(obj, bearing, elevation)
            cam = studio_view.Camera(512, 360, bearing, elevation, 2.5, pan)
            for a, b in zip(initial.project(*pivot)[:2], cam.project(*pivot)[:2]):
                self.assertAlmostEqual(a, b)

    def test_orbit_pan_zoom_inverse(self):
        for yaw, tilt in ((0, 12), (37, 33), (90, 75), (180, 45), (270, 20), (359, 32)):
            cam = studio_view.Camera(460, 376, yaw, tilt, 2.1, (41, -17))
            x, y, z = -2.25, 1.25, 3.45
            u, v, _ = cam.project(x, y, z)
            east, north = cam.plane(u, v, y)
            self.assertAlmostEqual(x, east)
            self.assertAlmostEqual(z, north)

    def test_depth_picking_uses_visible_faces_and_respects_arch_hole(self):
        near = studio.Placement("Block", 0, -1.5, 1, 3.7, 1)
        far = replace(near, z=1.5)
        for yaw, first in ((0, 0), (180, 1)):
            cam = studio_view.Camera(420, 384, yaw, 14)
            point = cam.project(0, 1.8, 0)[:2]
            self.assertEqual(studio_view.View(cam, [near, far], "Midnight").pick(*point), first)
            self.assertEqual(studio_view.View(cam, [far, near], "Midnight").pick(*point), 1-first)
        arch = studio.Placement.new("Arch", 0, 0)
        scene = studio_view.View(cam, [arch], "Gallery", 0)
        self.assertIsNone(scene.pick(*cam.project(0, 1.5, 0)[:2]))
        self.assertEqual(scene.pick(*cam.project(.87, 1.5, 0)[:2]), 0)
        self.assertIsNone(scene.pick(-1, -1))

    def test_all_edit_meshes_match_serialized_world(self):
        objects = [replace(studio.Placement.new(kind, i*3-4.5, 1.5), turn=31, y=.4)
                   for i, kind in enumerate(studio.SHAPES)]
        with tempfile.TemporaryDirectory() as td:
            plan = studio.free_plan("Studio", "Gallery", False, objects)
            wdb, _, _, _ = studio.export_world(td, plan)
            frames = worldfolder.open_world(wdb).world.root.children[-len(objects):]
            self.assertEqual(len(frames), len(objects))
            for obj, frame in zip(objects, frames):
                mesh = frame.meshes[0]
                visible = studio_view.faces(obj, "Gallery")
                self.assertEqual(len(visible), len(mesh.faces))
                matrix = frame.transform
                for (_, vertices, _), face in zip(visible, mesh.faces):
                    self.assertEqual(len(vertices), len(face.vertices))
                    for point, i in zip(vertices, face.vertices):
                        local = (*mesh.vertices[i], 1)
                        for k, axis in enumerate(point):
                            expected = sum(value*matrix[4*j+k] for j, value in enumerate(local))
                            self.assertAlmostEqual(axis, expected, places=4)

    def test_object_drafts_before_canvas_keys(self):
        try:
            import tkinter as tk
            root = tk.Tk()
        except ImportError:
            self.skipTest("Tk unavailable")
        except tk.TclError:
            self.skipTest("No display available")
        root.withdraw()
        self.addCleanup(root.destroy)
        module = runpy.run_path(str(ROOT / "tools/vchat_studio.pyw"))
        app = module["Studio"](root)
        self.addCleanup(app.worker.shutdown)
        d = app.designer
        block = studio.Placement.new("Block", 6, -4)
        d.select(d.objects.index(block))

        def type_field(name, text):
            d.fields[name].delete(0, "end")
            d.fields[name].insert(0, text)

        type_field("x", "5.4")
        d.solid.set(False)
        d.set_color("#ae90ef")
        d.key(SimpleNamespace(keysym="Right"))
        draft = replace(block, x=5.4, solid=False, color="#ae90ef")
        self.assertEqual(d.selected_object(), replace(draft, x=5.5))
        d.undo_btn.invoke()
        self.assertEqual(d.selected_object(), draft)
        d.undo_btn.invoke()
        self.assertEqual(d.selected_object(), block)
        d.redo_btn.invoke()
        d.redo_btn.invoke()
        type_field("turn", "35")
        d.key(SimpleNamespace(keysym="r"))
        self.assertEqual(d.selected_object(), replace(draft, x=5.5, turn=50))

        before = d.plan()
        history = list(d.history)
        type_field("width", "bad")
        with self.assertRaisesRegex(ValueError, "numbers"):
            d.key(SimpleNamespace(keysym="Up"))
        self.assertEqual(d.plan(), before)
        self.assertEqual(d.history, history)
        self.assertEqual(d.fields["width"].get(), "bad")
        type_field("width", "1.3")
        corrected = replace(d.selected_object(), width=1.3)
        d.undo_btn.invoke()
        self.assertEqual(d.plan(), before)
        d.redo_btn.invoke()
        self.assertEqual(d.selected_object(), corrected)
        for remove, value in ((d.delete_btn.invoke, "1.4"), (d.clear, "1.5")):
            type_field("width", value)
            remove()
            self.assertIsNone(d.selected_object())
            d.undo_btn.invoke()
            self.assertEqual(d.selected_object(), replace(corrected, width=float(value)))

    def test_designer_handles_undo_validation_and_round_trip(self):
        try:
            import tkinter as tk
        except ImportError:
            self.skipTest("Tk unavailable")
        try:
            root = tk.Tk()
        except tk.TclError:
            self.skipTest("No display available")
        root.withdraw()
        self.addCleanup(root.destroy)
        module = runpy.run_path(str(ROOT / "tools/vchat_studio.pyw"))
        app = module["Studio"](root)
        self.addCleanup(app.worker.shutdown)
        d = app.designer
        d.spatial_btn.invoke()
        self.assertTrue(d.is_3d)

        def event(x, y):
            return SimpleNamespace(x=round(x), y=round(y))

        d.right_click(event(90, 90), pan=True)
        d.navigate(event(101, 77))
        d.end_navigation(None)
        self.assertEqual(d.pan, (11, -13))
        anchor = event(100, 140)
        world = d.view.camera.plane(anchor.x, anchor.y)
        d.zoom(1.2, anchor)
        for actual, expected in zip(d.view.camera.plane(anchor.x, anchor.y), world):
            self.assertAlmostEqual(actual, expected)
        d.fit()
        self.assertEqual(d.pan, (0, 0))
        # A selected object should stay under the cursor without adding to undo history.
        plan = d.plan()
        block = studio.Placement.new("Block", 6, -4)
        pivot = (block.x, block.y+block.height/2, block.z)
        d.select(d.objects.index(block))
        mouse = event(*d.view.camera.project(*pivot)[:2])
        for _ in range(8):
            d.zoom(1.15, mouse)
        fixed = d.view.camera.project(*pivot)[:2]
        d.right_click(mouse)
        for dx, dy in ((-60, 0), (-115, 70), (12, -45), (0, 0)):
            d.navigate(event(mouse.x+dx, mouse.y+dy))
            for a, b in zip(d.view.camera.project(*pivot)[:2], fixed):
                self.assertAlmostEqual(a, b)
            self.assertEqual(set(d.handles), {"Lift", "Height", "Turn", "Scale"})
        d.end_navigation(None)
        self.assertEqual(d.selected_object(), block)
        self.assertEqual(d.plan(), plan)
        self.assertEqual(d.history, [])
        d.fit()
        self.assertEqual((d.pan, d.zoom_factor, d.bearing, d.elevation), ((0, 0), 1., 27., 33.))
        d.select(None)
        d.right_click(event(150, 160))
        d.navigate(event(96, 180))
        d.end_navigation(None)
        self.assertEqual(d.bearing, 0.)
        self.assertEqual(d.pan, (0, 0))
        d.zoom(1.5)
        cam = d.view.camera
        d.brush.set("Block")
        d.click(event(*cam.project(-3, 0, -3)[:2]))
        self.assertEqual(len(d.objects), len(studio.START)+1)
        d.brush.set("Select / move")
        d.select(None)
        u, v, _ = cam.project(-3, .5, -3)
        d.click(event(u, v))
        d.motion(event(u+cam.unit, v))
        d.release(None)
        self.assertAlmostEqual(d.selected_object().x, -2, delta=.08)
        for tool, dx, dy in (("Turn", 46, 0), ("Scale", -53, 0), ("Lift", 0, -17), ("Height", 0, -9)):
            before = d.selected_object()
            x, y = d.handles[tool]
            d.click(event(x, y))
            d.motion(event(x+dx/2, y+dy/2))
            d.motion(event(x+dx, y+dy))
            d.release(None)
            after = d.selected_object()
            self.assertEqual(after, cam.transform(before, tool, dx, dy))
            d.undo_btn.invoke()
            self.assertEqual(d.selected_object(), before)
            d.redo_btn.invoke()
            self.assertEqual(d.selected_object(), after)
        edited = d.plan()
        selected = d.selected_object()
        d.click(event(*cam.project(selected.x, selected.y+.4, selected.z)[:2]))
        d.motion(event(-500, -500))
        d.release(None)
        self.assertEqual(d.plan(), edited)
        self.assertIn("inside the room", app.status.get())
        d.plan_btn.invoke()
        self.assertEqual(d.plan(), edited)
        d.key(SimpleNamespace(keysym="z", state=4))
        self.assertNotEqual(d.plan(), edited)
        d.key(SimpleNamespace(keysym="y", state=4))
        self.assertEqual(d.plan(), edited)
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "view.json"
            with patch.object(module["filedialog"], "asksaveasfilename", return_value=str(path)):
                d.save()
            d.commit([], None)
            with patch.object(module["filedialog"], "askopenfilename", return_value=str(path)), \
                    patch.object(module["messagebox"], "askyesno", return_value=True):
                d.load()
            d.spatial_btn.invoke()
            self.assertEqual(d.plan(), edited)
            self.assertEqual(json.loads(path.read_text()), edited)
            self.assertIn(len(studio.START), d.view.indices)


if __name__ == "__main__":
    unittest.main()
