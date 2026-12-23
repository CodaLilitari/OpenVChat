"""Focused regressions for previewing the current artwork without replacing files."""
import runpy
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import patch

try:
    import tkinter as tk
except ImportError:
    tk = None

if tk:
    gui = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/vchat_studio.pyw"))
    studio, avatar = gui["studio"], gui["avatar"]


@unittest.skipUnless(tk, "Tk unavailable")
class ClassicPreview(unittest.TestCase):
    def setUp(self):
        self.plan = studio.make_plan("My room", "Gallery", False, studio.START)
        self.png, _ = studio.make_avatar(studio.CHARACTER_COLORS, "orb")

    def test_current_artwork_is_staged_and_removed(self):
        with patch.object(gui["subprocess"], "Popen") as launch:
            launch.return_value.wait.return_value = 0
            preview = gui["start_avatar_preview"](Path("client"), self.plan, self.png)
            args = launch.call_args.args[0]
            root = launch.call_args.kwargs["cwd"]
            self.assertEqual(Path(args[args.index("--config")+1]).parent, root)
            self.assertEqual(Path(args[args.index("--vchat-root")+1]), root)
            self.assertEqual(args[args.index("--server")+1], "")
            self.assertEqual(args[args.index("--renderer")+1], "classic")
            name = args[args.index("--world")+1]
            filename = args[args.index("--avatar")+1]
            self.assertEqual((root/"Shared"/"Avatars"/filename).read_bytes(), self.png)
            self.assertFalse(studio.inspect(root/"Worlds"/name)[-1])
            self.assertEqual(self.plan["name"], "My room")
            self.assertEqual(gui["finish_avatar_preview"](*preview), 0)
            self.assertFalse(root.exists())

    def test_start_failure_removes_temporary_room(self):
        with patch.object(gui["subprocess"], "Popen", side_effect=OSError("client missing")) as launch:
            with self.assertRaisesRegex(OSError, "client missing"):
                gui["start_avatar_preview"](Path("missing"), self.plan, self.png)
            self.assertFalse(launch.call_args.kwargs["cwd"].exists())


@unittest.skipUnless(tk, "Tk unavailable")
class AvatarWorkflow(unittest.TestCase):
    def setUp(self):
        try:
            self.root = tk.Tk()
        except tk.TclError:
            self.skipTest("No Tk display")
        self.root.withdraw()
        self.addCleanup(self.root.destroy)
        self.app = gui["Studio"](self.root)
        self.addCleanup(self.app.worker.shutdown)
        self.editor = self.app.avatar
        self.errors = []
        self.root.report_callback_exception = lambda kind, value, tb: self.errors.append(value)
        self.editor.generate()
        self.finish()

    def finish(self):
        deadline = time.monotonic() + 20
        while self.app.busy or self.editor.timer:
            self.root.update()
            self.assertLess(time.monotonic(), deadline)
            time.sleep(.01)
        self.assertFalse(self.errors)

    def test_play_keeps_target_during_and_after_gesture(self):
        editor = self.editor
        editor.frame_choice.current(avatar.IDLE_B)
        editor.select(None)
        self.assertEqual(editor.gesture.get(), "Idle B")
        editor.play()
        self.assertEqual(editor.snapshot().frame, avatar.IDLE_B)
        self.finish()
        self.assertEqual(editor.snapshot().frame, avatar.IDLE_B)
        editor.play()
        editor.stop()
        self.assertEqual(editor.snapshot().frame, avatar.IDLE_B)
        self.assertEqual(len(editor.thumbs), 20)

    def test_open_snapshot_blocks_duplicates_until_closed(self):
        editor = self.editor
        with patch.dict(editor.try_classic.__globals__, choose_client=lambda: Path("client")), \
                patch.object(gui["subprocess"], "Popen") as launch:
            process = launch.return_value
            process.poll.return_value = None
            process.wait.return_value = 0
            editor.try_btn.invoke()
            self.finish()
            root = launch.call_args.kwargs["cwd"]
            self.assertTrue(root.exists())
            editor.pending()
            self.assertTrue(editor.try_btn.instate(["disabled"]))
            editor.try_classic()
            self.assertEqual(launch.call_count, 1)
            editor.accessory.set("None")
            editor.pending()
            process.poll.return_value = 0
            deadline = time.monotonic() + 5
            while editor.preview:
                self.root.update()
                self.assertLess(time.monotonic(), deadline)
                time.sleep(.02)
            self.assertFalse(root.exists())
            self.assertTrue(editor.try_btn.instate(["disabled"]))
            editor.undo()
            self.assertFalse(editor.try_btn.instate(["disabled"]))
            self.assertFalse(self.errors)

    def test_regenerate_keeps_pose_on_edit_undo_and_reopen(self):
        editor = self.editor
        editor.frame_choice.current(avatar.WAVE_B)
        editor.select(None)
        before = editor.snapshot()
        editor.accessory.set("Orb")
        editor.pending()
        editor.create_btn.invoke()
        self.finish()
        after = editor.snapshot()
        self.assertEqual((after.frame, after.gesture), (avatar.WAVE_B, before.gesture))
        self.assertEqual(after.accessory, "orb")
        self.assertNotEqual(after.png, before.png)
        editor.undo_btn.invoke()
        self.finish()
        self.assertEqual(editor.snapshot(), before)
        editor.redo_btn.invoke()
        self.finish()
        self.assertEqual(editor.snapshot(), after)
        with tempfile.TemporaryDirectory() as temp:
            path = str(Path(temp) / "Wave.avatar.json")
            with patch.object(gui["filedialog"], "asksaveasfilename", return_value=path):
                editor.project_btn.invoke()
            editor.frame_choice.current(avatar.FRONT)
            editor.select(None)
            with patch.object(gui["filedialog"], "askopenfilename", return_value=path):
                editor.open_btn.invoke()
            self.finish()
            self.assertEqual(editor.snapshot(), after)


if __name__ == "__main__":
    unittest.main()
