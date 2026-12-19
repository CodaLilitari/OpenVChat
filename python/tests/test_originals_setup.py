"""Tests for shared V-Chat originals config, asset scanning, safe archive import, and MCP/CLI integration."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

PYTHON_DIR = Path(__file__).resolve().parents[1]
REPO_ROOT = PYTHON_DIR.parent
if str(PYTHON_DIR) not in sys.path:
    sys.path.insert(0, str(PYTHON_DIR))

from openvchat_mcp import tools as mcp_tools
from openvchat_mcp.server import Server
from vchatfmt import avatar, build, originals, png8


def _make_sample_world(folder: Path) -> None:
    spec = {
        "background": "#102030",
        "things": [{"kind": "room", "name": "hall", "at": [0, 0, 0], "size": [10, 4, 10], "color": "#446688"}],
        "entry": {"at": [0, 0], "facing": 0},
    }
    build.build_world(spec, str(folder), str(folder))
    (folder / "Images").mkdir(exist_ok=True)
    (folder / "Images" / "wall.gif").write_bytes(b"GIF89a")
    (folder / "Sounds").mkdir(exist_ok=True)
    (folder / "Sounds" / "enter.wav").write_bytes(b"RIFF\x24\x00\x00\x00WAVE")


class OriginalsSetupTests(unittest.TestCase):
    def test_config_roundtrip_preserves_existing_keys_and_precedence(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            cfg = root / "nested" / "openvchat.ini"
            v1 = root / "vchat1"
            v2 = root / "vchat2"
            v1.mkdir()
            v2.mkdir()

            originals.save_ini({"nick": "Vespera", "renderer": "modern"}, cfg)
            originals.save_configured_paths(v1, binaries_dir=v1 / "Binaries", config_path=cfg)
            loaded = originals.load_ini(cfg)
            self.assertEqual(loaded["nick"], "Vespera")
            self.assertEqual(loaded["renderer"], "modern")
            self.assertEqual(loaded["vchat_root"], str(v1.resolve()))

            # Without OPENVCHAT_ORIGINALS, openvchat.ini wins
            with mock.patch.dict(os.environ, {"OPENVCHAT_CONFIG": str(cfg)}, clear=False):
                os.environ.pop("OPENVCHAT_ORIGINALS", None)
                self.assertEqual(originals.get_configured_root(auto_detect=False), str(v1.resolve()))

            # With OPENVCHAT_ORIGINALS set, env var overrides openvchat.ini
            with mock.patch.dict(os.environ, {"OPENVCHAT_CONFIG": str(cfg), "OPENVCHAT_ORIGINALS": str(v2)}):
                self.assertEqual(originals.get_configured_root(auto_detect=False), str(v2))

    def test_import_zip_with_nested_world_zip_avatars_and_zipslip_guard(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            src_world = root / "src_world"
            _make_sample_world(src_world)

            # Build nested world zip
            nested_zip = root / "Gallery.zip"
            with zipfile.ZipFile(nested_zip, "w") as zf:
                for p in src_world.rglob("*"):
                    if p.is_file():
                        zf.write(p, f"Gallery/{p.relative_to(src_world)}")

            # Build outer zip including a malicious zip-slip entry and a fake binary + avatar
            outer_zip = root / "vchat_bundle.zip"
            with zipfile.ZipFile(outer_zip, "w") as zf:
                zf.write(nested_zip, "WORLDS/Gallery.zip")
                zf.writestr("AVATARS/Default.png", png8.SIGNATURE + b"fake")
                zf.writestr("vchat20.exe", b"MZ-test-stub")
                zf.writestr("../../escaped_evil.txt", b"should-never-be-written")

            dest = root / "extracted"
            cfg = root / "openvchat.ini"
            res = originals.import_from_source(outer_zip, dest_dir=dest, save_config=True, config_path=cfg)

            self.assertFalse((root / "escaped_evil.txt").exists())
            self.assertEqual(res.source_kind, "zip")
            self.assertIn("Gallery", res.report.worlds)
            self.assertGreaterEqual(res.report.avatar_count, 1)
            self.assertGreaterEqual(res.report.texture_count, 1)
            self.assertGreaterEqual(res.report.sound_count, 1)
            vchat_bin = next(b for b in res.report.binaries if b.name == "vchat20.exe")
            self.assertEqual(vchat_bin.status, "unknown")  # stub doesn't match official SHA-256
            # Check the import's INI even when running the full installed-world suite.
            with mock.patch.dict(os.environ, {"OPENVCHAT_ORIGINALS": ""}):
                self.assertEqual(originals.get_configured_root(config_path=cfg, auto_detect=False), str(dest.resolve()))

    def test_cli_and_mcp_use_shared_config(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            vchat_dir = root / "VChatInstall"
            _make_sample_world(vchat_dir / "Worlds" / "Lobby")
            (vchat_dir / "Shared" / "Avatars").mkdir(parents=True)
            (vchat_dir / "Shared" / "Avatars" / "Default.png").write_bytes(png8.SIGNATURE + b"x")
            cfg = root / "openvchat.ini"

            # Run tools/vchat_setup_gui.py in CLI mode (--import + --json)
            env = dict(os.environ)
            env.pop("OPENVCHAT_ORIGINALS", None)
            env["OPENVCHAT_CONFIG"] = str(cfg)
            proc = subprocess.run(
                [sys.executable, str(REPO_ROOT / "tools" / "vchat_setup_gui.py"),
                 "--import", str(vchat_dir), "--config", str(cfg), "--json"],
                capture_output=True, text=True, env=env, check=True,
            )
            payload = json.loads(proc.stdout)
            self.assertEqual(payload["worlds"], 1)
            self.assertGreaterEqual(payload["avatars"], 1)

            # Verify python -m vchatfmt setup --scan --json reads the saved config
            env["PYTHONPATH"] = str(PYTHON_DIR)
            scan_proc = subprocess.run(
                [sys.executable, "-m", "vchatfmt", "setup", "--scan", "--config", str(cfg), "--json"],
                capture_output=True, text=True, env=env, check=True,
            )
            scan_data = json.loads(scan_proc.stdout)
            self.assertTrue(scan_data["configured"])
            self.assertIn("Lobby", scan_data["worlds"])

            # Verify MCP server find_worlds (without root arg!) and originals_status pick up shared config
            with mock.patch.dict(os.environ, {"OPENVCHAT_CONFIG": str(cfg)}, clear=False):
                os.environ.pop("OPENVCHAT_ORIGINALS", None)
                srv = Server("openvchat", "test", mcp_tools.TOOLS)
                resp_st = srv.handle({"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                                      "params": {"name": "originals_status", "arguments": {}}})
                st = resp_st["result"]["structuredContent"]
                self.assertTrue(st["configured"])
                self.assertEqual(st["world_count"], 1)

                resp_fw = srv.handle({"jsonrpc": "2.0", "id": 2, "method": "tools/call",
                                      "params": {"name": "find_worlds", "arguments": {}}})
                fw = resp_fw["result"]["structuredContent"]
                self.assertEqual(len(fw["worlds"]), 1)
                self.assertEqual(fw["worlds"][0]["name"], "Lobby")


if __name__ == "__main__":
    unittest.main()
