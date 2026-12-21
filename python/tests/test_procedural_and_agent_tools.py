"""Tests for procedural textures/WAVs/avatars, extended build_world primitives, and new MCP tools."""

import os
import sys
import tempfile
import unittest
from pathlib import Path

PYTHON_DIR = Path(__file__).resolve().parents[1]
REPO_ROOT = PYTHON_DIR.parent
if str(PYTHON_DIR) not in sys.path:
    sys.path.insert(0, str(PYTHON_DIR))
if str(REPO_ROOT / "examples") not in sys.path:
    sys.path.insert(0, str(REPO_ROOT / "examples"))

from openvchat_mcp import tools as mcp_tools
from openvchat_mcp.server import Server
from vchatfmt import avatar, build, procedural, worldfolder


class ProceduralAndExtendedBuilderTests(unittest.TestCase):
    def test_all_texture_patterns_and_animated_strips(self):
        for pat in procedural.TEXTURE_PATTERNS:
            pic = procedural.generate_texture(pat, width=32, height=32, frames=2 if pat in ("aurora", "portal") else 1)
            self.assertEqual(pic.width, 32)
            self.assertEqual(pic.height, 64 if pat in ("aurora", "portal") else 32)

    def test_all_sound_presets_produce_valid_wav(self):
        for preset in procedural.SOUND_PRESETS:
            raw = procedural.generate_wav(preset, duration_s=0.25)
            self.assertEqual(raw[:4], b"RIFF")
            self.assertEqual(raw[8:12], b"WAVE")
            self.assertGreater(len(raw), 1000)

    def test_procedural_character_avatar_passes_all_vchat_checks(self):
        with tempfile.TemporaryDirectory() as td:
            out_png = os.path.join(td, "Vespera.png")
            out_vwp = os.path.join(td, "Vespera.vwp")
            srv = Server("openvchat", "test", mcp_tools.TOOLS)

            r1 = srv.handle({"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                             "params": {"name": "make_character_avatar",
                                        "arguments": {"out": out_png, "accessory": "lantern"}}})
            self.assertFalse(r1["result"].get("isError"), r1)
            self.assertEqual(r1["result"]["structuredContent"]["problems"], [])
            av = avatar.load(out_png)
            self.assertEqual(av.problems(), [])
            self.assertEqual((av.image.width, av.image.height), (128, 2560))

            r2 = srv.handle({"jsonrpc": "2.0", "id": 2, "method": "tools/call",
                             "params": {"name": "make_character_avatar",
                                        "arguments": {"out": out_vwp, "password": "Starlight99"}}})
            self.assertFalse(r2["result"].get("isError"), r2)
            av_priv = avatar.load(out_vwp, password="Starlight99")
            self.assertEqual(av_priv.problems(), [])

    def test_extended_build_primitives_and_soundscape(self):
        with tempfile.TemporaryDirectory() as td:
            spec = {
                "background": "#0c1028",
                "ambient": "#9098c0",
                "entry": {"at": [0, -4], "facing": 0},
                "sounds": {
                    "background": "preset:ambient_twilight",
                    "enter": "preset:chime_enter",
                    "collide": "preset:soft_thud",
                },
                "things": [
                    {"kind": "room", "name": "base", "size": [12, 4, 12], "floor": "#223344", "walls": "#334455", "ceiling": None},
                    {"kind": "dome", "name": "sky", "at": [0, 4, 0], "radius": 8, "height": 5, "rings": 4, "sides": 10, "inward": True, "surface": "#101838"},
                    {"kind": "sphere", "name": "orb", "at": [0, 2.5, 0], "radius": 0.6, "rings": 5, "sides": 10, "surface": "#88d8ff", "spin": 2.0},
                    {"kind": "ring", "name": "halo", "at": [0, 2.5, 0], "major_radius": 1.2, "minor_radius": 0.1, "segments": 12, "tube_segments": 6, "tilt": 30, "surface": "#e0b858"},
                    {"kind": "pyramid", "name": "spire", "at": [-3, 0, 2], "radius": 0.5, "height": 1.5, "sides": 4, "surface": "#c8a048", "solid": True},
                    {"kind": "arch", "name": "gate", "at": [0, 0, 5], "width": 3.0, "height": 3.4, "depth": 0.5, "thickness": 0.4, "segments": 6, "facing": 180, "surface": "#606888", "solid": True},
                    {"kind": "light", "name": "lamp", "light_type": "point", "at": [0, 3, 0], "color": "#ffd890"},
                ],
            }
            rep = build.build_world(spec, td, td)
            self.assertGreater(rep["faces"], 100)
            self.assertEqual(len(rep["sounds"]), 3)
            self.assertTrue(os.path.isfile(os.path.join(td, "Sounds", "sound.htm")))
            wf = worldfolder.open_world(td)
            self.assertEqual(wf.check(), [])
            # Verify tiled surfaces set WRAP_U/WRAP_V flags
            spec_tiled = {
                "things": [
                    {"kind": "room", "name": "tiled", "size": [10, 4, 10], "floor": "#223344", "walls": "#334455", "tile": 2.0}
                ]
            }
            td2 = os.path.join(td, "tiled_world")
            build.build_world(spec_tiled, td2, td)
            wf2 = worldfolder.open_world(td2)
            room_frame = wf2.world.find("tiled")
            self.assertIsNotNone(room_frame)
            flags_seen = {f.flags for m in room_frame.meshes for f in m.faces}
            self.assertIn(3, flags_seen)  # WRAP_U | WRAP_V

    def test_starlight_observatory_example_builds_cleanly(self):
        import build_starlight_observatory

        with tempfile.TemporaryDirectory() as td:
            res = build_starlight_observatory.build_observatory_and_avatar(td)
            self.assertEqual(res["world_problems"], [])
            self.assertEqual(res["avatar_info"]["problems"], [])
            self.assertTrue(os.path.isfile(res["map_path"]))
            self.assertTrue(os.path.isfile(res["avatar_sheet_path"]))
            self.assertGreater(res["world_report"]["faces"], 400)

    def test_two_tour_guides_do_not_talk_forever(self):
        import starlight_tour_agent

        guides = {}
        said = []

        class Room:
            """Hears one guide and passes it to the other, as a channel would."""

            def __init__(self, me, other):
                self.me, self.other = me, other

            def handle(self, request):
                tool, args = request["params"]["name"], request["params"]["arguments"]
                said.append((self.me, tool))
                heard = {"vchat_say": {"kind": "said", "text": args.get("text")},
                         "vchat_gesture": {"kind": "gesture", "gesture": args.get("gesture", "") + "s"}}.get(tool)
                if heard and len(said) < 2000:
                    queue.append((self.other, {"who": self.me, **heard}))
                return {"result": {"content": [], "structuredContent": {}}}

        queue = []
        for me, other in (("Ann", "Ben"), ("Ben", "Ann")):
            guides[me] = starlight_tour_agent.StarlightTourGuide(Room(me, other), nick=me)
        queue.append(("Ann", {"kind": "arrived", "who": "Ben"}))
        while queue:
            to, event = queue.pop(0)
            guides[to].handle_events([event])
        self.assertLess(len(said), 200)

    def test_starlight_tour_agent_demo(self):
        import starlight_tour_agent

        res = starlight_tour_agent.run_local_demo(verbose=False)
        actions = res["guide_actions"]
        self.assertTrue(any(a["action"] == "greet" and a["who"] == "Stargazer" for a in actions), actions)
        self.assertTrue(any(a["action"] == "reply" and a.get("topic") == "astrolabe" for a in actions), actions)
        tours = [a for a in actions if a["action"] == "tour"]
        self.assertEqual(len(tours), 1, actions)
        self.assertEqual(
            tours[0]["stops"],
            ["astrolabe_base", "east_window", "portal01", "observatory_plaque"],
        )
        self.assertTrue(any(a["action"] == "gesture" and a.get("topic") == "silly" for a in actions), actions)
        said_texts = [e.get("text", "") for e in res["visitor_events"] if e.get("kind") == "said"]
        self.assertTrue(any("Welcome to Starlight Observatory" in t for t in said_texts))
        self.assertTrue(any("completes our tour" in t for t in said_texts))
        gestures = [e.get("gesture", "") for e in res["visitor_events"] if e.get("kind") == "gesture"]
        self.assertGreaterEqual(len(gestures), 4)


if __name__ == "__main__":
    unittest.main()
