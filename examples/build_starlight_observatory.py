#!/usr/bin/env python3
"""Build an original V-Chat 2.0 world (StarlightObservatory) and 20-frame avatar (Vespera.png)
strictly through OpenVChat's MCP tools.

Apache-2.0 with the OpenVChat AI Attribution Addendum (100% original procedural art,
geometry, and audio — zero Microsoft files).

Usage:
    python examples/build_starlight_observatory.py [output-root]
Default output-root is ~/.local/share/openvchat/demo (or %LOCALAPPDATA%\\OpenVChat\\demo).
"""

from __future__ import annotations

import argparse
import base64
import math
import os
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
PYTHON_DIR = REPO_ROOT / "python"
if str(PYTHON_DIR) not in sys.path:
    sys.path.insert(0, str(PYTHON_DIR))

from openvchat_mcp import __version__, tools as mcp_tools  # noqa: E402
from openvchat_mcp.server import Server  # noqa: E402
from vchatfmt import letters, originals  # noqa: E402


def _call(srv: Server, name: str, **arguments) -> dict:
    resp = srv.handle({
        "jsonrpc": "2.0",
        "id": 1,
        "method": "tools/call",
        "params": {"name": name, "arguments": arguments},
    })
    res = resp["result"]
    if res.get("isError"):
        raise RuntimeError(f"MCP tool {name} failed: {res['content'][0]['text']}")
    return res


def build_observatory_and_avatar(out_root: str | Path, server_host: str = "localhost") -> dict:
    """Build StarlightObservatory + Vespera.png (+ map & avatar contact sheet) via MCP tools."""
    out_root = Path(os.path.expanduser(str(out_root))).resolve()
    world_dir = out_root / "Worlds" / "StarlightObservatory"
    shared_avatars = out_root / "Shared" / "Avatars"
    world_avatars = world_dir / "Avatars"
    shared_avatars.mkdir(parents=True, exist_ok=True)
    world_avatars.mkdir(parents=True, exist_ok=True)

    srv = Server("openvchat", __version__, mcp_tools.TOOLS)

    with tempfile.TemporaryDirectory(prefix="ovc_starlight_tex_") as tex_tmp:
        tex_dir = Path(tex_tmp)

        # 1. Generate all original procedural textures through make_texture MCP tool
        textures_cfg = [
            ("starfield", "starfield.png", 256, 256, 1, 101,
             {"primary": "#0c1030", "secondary": "#34266a", "accent": "#fff4cc"}),
            ("marble", "marble.png", 128, 128, 1, 202,
             {"primary": "#1c223c", "secondary": "#3b4770", "accent": "#dab25c"}),
            ("stone", "stone.png", 128, 128, 1, 303,
             {"primary": "#3c425c", "secondary": "#24283c", "accent": "#7682a6"}),
            ("brass", "brass.png", 128, 128, 1, 404,
             {"primary": "#b88c38", "secondary": "#f0ca72", "accent": "#74501c"}),
            ("stained_glass", "stained_glass.png", 128, 256, 1, 505,
             {"primary": "#1a2458", "secondary": "#5c92e0", "accent": "#fad472"}),
            ("aurora", "aurora.png", 128, 128, 4, 606,
             {"primary": "#0e1636", "secondary": "#40e4c4", "accent": "#b46cf6"}),
            ("portal", "portal.png", 128, 128, 1, 707,
             {"primary": "#241252", "secondary": "#6cc6ff", "accent": "#ee98ff"}),
            ("plaque", "plaque.png", 128, 128, 1, 808,
             {"primary": "#1a1e38", "secondary": "#e0b860", "accent": "#80d8ff"}),
        ]
        tex_map = {}
        for key, fname, w, h, frames, seed, cols in textures_cfg:
            path = str(tex_dir / fname)
            _call(srv, "make_texture", pattern=key, out=path, width=w, height=h,
                  frames=frames, seed=seed, colors=cols, overwrite=True)
            tex_map[key] = path

        # 2. Compose the Starlight Observatory 3D world specification
        things = [
            # Main chamber walls & marble floor (open ceiling -> sky dome rises above!)
            {
                "kind": "room",
                "name": "observatory_hall",
                "at": [0, 0, 0],
                "size": [18, 4.4, 18],
                "floor": "marble",
                "walls": "stone",
                "ceiling": None,
                "tile": 2.25,
                "drawing": "unlit",
            },
            # Vaulted starfield sky-dome overhead
            {
                "kind": "dome",
                "name": "starlight_dome",
                "at": [0, 4.2, 0],
                "radius": 13.0,
                "height": 7.5,
                "rings": 6,
                "sides": 16,
                "inward": True,
                "surface": "starfield",
                "tile": 2.0,
                "drawing": "unlit",
            },
            # Central stepped pedestal for the spinning brass armillary astrolabe
            {
                "kind": "column",
                "name": "astrolabe_base",
                "at": [0, 0, 0],
                "radius": 1.6,
                "height": 0.45,
                "sides": 8,
                "surface": "marble",
                "top": "brass",
                "solid": True,
                "drawing": "unlit",
            },
            {
                "kind": "column",
                "name": "astrolabe_plinth",
                "at": [0, 0.45, 0],
                "radius": 0.85,
                "height": 0.75,
                "sides": 8,
                "surface": "stone",
                "top": "brass",
                "drawing": "unlit",
            },
            # Luminous celestial core & three counter-rotating brass armillary rings
            {
                "kind": "sphere",
                "name": "celestial_core",
                "at": [0, 3.25, 0],
                "radius": 0.52,
                "rings": 6,
                "sides": 14,
                "surface": "plaque",
                "spin": 2.0,
                "drawing": "unlit",
            },
            {
                "kind": "ring",
                "name": "armillary_inner",
                "at": [0, 3.25, 0],
                "major_radius": 1.05,
                "minor_radius": 0.08,
                "segments": 18,
                "tube_segments": 6,
                "tilt": 24,
                "surface": "brass",
                "spin": 3.2,
                "drawing": "unlit",
            },
            {
                "kind": "ring",
                "name": "armillary_mid",
                "at": [0, 3.25, 0],
                "major_radius": 1.45,
                "minor_radius": 0.09,
                "segments": 20,
                "tube_segments": 6,
                "tilt": -36,
                "surface": "brass",
                "spin": -2.1,
                "drawing": "unlit",
            },
            {
                "kind": "ring",
                "name": "armillary_outer",
                "at": [0, 3.25, 0],
                "major_radius": 1.85,
                "minor_radius": 0.10,
                "segments": 22,
                "tube_segments": 6,
                "tilt": 68,
                "surface": "brass",
                "spin": 1.4,
                "drawing": "unlit",
            },
            # Four cardinal architectural stone archways
            {"kind": "arch", "name": "north_arch", "at": [0, 0, 7.6], "width": 4.2, "height": 4.2, "depth": 0.8, "thickness": 0.55, "facing": 180, "surface": "stone", "tile": 1.5},
            {"kind": "arch", "name": "south_arch", "at": [0, 0, -7.6], "width": 4.2, "height": 4.2, "depth": 0.8, "thickness": 0.55, "facing": 0, "surface": "stone", "tile": 1.5},
            {"kind": "arch", "name": "east_arch", "at": [7.6, 0, 0], "width": 4.2, "height": 4.2, "depth": 0.8, "thickness": 0.55, "facing": 270, "surface": "stone", "tile": 1.5},
            {"kind": "arch", "name": "west_arch", "at": [-7.6, 0, 0], "width": 4.2, "height": 4.2, "depth": 0.8, "thickness": 0.55, "facing": 90, "surface": "stone", "tile": 1.5},
            # Luminous stained-glass rose windows in East & West alcoves
            {"kind": "panel", "name": "east_window", "at": [8.75, 0.35, 0], "size": [3.0, 3.6], "facing": 270, "surface": "stained_glass", "two_sided": False},
            {"kind": "panel", "name": "west_window", "at": [-8.75, 0.35, 0], "size": [3.0, 3.6], "facing": 90, "surface": "stained_glass", "two_sided": False},
            # Animated shimmering aurora friezes along the upper walls (ANIM0420)
            {"kind": "panel", "name": "aurora_north", "at": [0, 3.3, 8.8], "size": [14.0, 1.0], "facing": 180, "surface": "aurora", "animated": {"frames": 4, "seconds_each": 0.20}, "two_sided": False},
            {"kind": "panel", "name": "aurora_south", "at": [0, 3.3, -8.8], "size": [14.0, 1.0], "facing": 0, "surface": "aurora", "animated": {"frames": 4, "seconds_each": 0.20}, "two_sided": False},
            {"kind": "panel", "name": "aurora_east", "at": [8.8, 3.3, 0], "size": [14.0, 1.0], "facing": 270, "surface": "aurora", "animated": {"frames": 4, "seconds_each": 0.20}, "two_sided": False},
            {"kind": "panel", "name": "aurora_west", "at": [-8.8, 3.3, 0], "size": [14.0, 1.0], "facing": 90, "surface": "aurora", "animated": {"frames": 4, "seconds_each": 0.20}, "two_sided": False},
            # Walk-in celestial portal in the North alcove
            {
                "kind": "portal",
                "name": "portal01",
                "at": [0, 0.15, 8.35],
                "size": [2.2, 3.0],
                "facing": 180,
                "surface": "portal",
                "server": server_host,
                "channel": "#V-ChatLobby",
                "description": "Walk through to return to the V-Chat Lobby",
                "walk_in": True,
            },
            # Observatory plaque with OpenVChat web link on the South alcove
            {
                "kind": "panel",
                "name": "observatory_plaque",
                "at": [0, 1.2, -8.7],
                "size": [2.2, 2.2],
                "facing": 0,
                "surface": "plaque",
                "link": {
                    "url": "https://github.com/CodaLilitari/OpenVChat",
                    "description": "Starlight Observatory — built with OpenVChat MCP tools",
                },
            },
            # Lighting: warm astrolabe core + moonlight directional
            {"kind": "light", "name": "core_glow", "light_type": "point", "at": [0, 3.0, 0], "color": "#ffd890"},
            {"kind": "light", "name": "moonlight", "light_type": "directional", "at": [0, 10, 0], "direction": [0.3, -1.0, 0.2], "color": "#8cb4ff"},
        ]

        # 8 octagonal colonnade columns + 4 corner brass star-spires
        for i in range(8):
            ang = math.radians(i * 45.0 + 22.5)
            cx, cz = 6.2 * math.sin(ang), 6.2 * math.cos(ang)
            things.append({
                "kind": "column",
                "name": f"pillar_{i + 1:02d}",
                "at": [cx, 0, cz],
                "radius": 0.38,
                "height": 4.2,
                "sides": 10,
                "surface": "stone",
                "top": "brass",
                "tile": 1.2,
                "solid": True,
                "drawing": "unlit",
            })
        for idx, (px, pz) in enumerate(((-6.8, 6.8), (6.8, 6.8), (-6.8, -6.8), (6.8, -6.8)), start=1):
            things.append({
                "kind": "box",
                "name": f"spire_base_{idx:02d}",
                "at": [px, 0, pz],
                "size": [1.1, 0.9, 1.1],
                "surface": "stone",
                "top": "brass",
                "solid": True,
            })
            things.append({
                "kind": "pyramid",
                "name": f"star_spire_{idx:02d}",
                "at": [px, 0.9, pz],
                "radius": 0.45,
                "height": 1.4,
                "sides": 4,
                "surface": "brass",
                "spin": 1.8 if idx % 2 else -1.8,
            })

        spec = {
            "about": "Starlight Observatory — an original OpenVChat twilight rotunda built entirely via MCP tools.",
            "background": "#0c1028",
            "ambient": "#a4aed8",
            "textures": tex_map,
            "entry": {"at": [0, -5.8], "facing": 0},
            "overview": {"at": [0, 7.2, -7.8], "look_at": [0, 2.2, 0.5]},
            "limits": {"bottom": 1.4, "top": 9.0},
            "sounds": {
                "background": "preset:ambient_twilight",
                "enter": "preset:chime_enter",
                "collide": "preset:soft_thud",
                "exit": "preset:chime_exit",
            },
            "things": things,
        }

        # 3. Build, check, and map the world via MCP tools
        build_res = _call(srv, "build_world", spec=spec, folder=str(world_dir), overwrite=True)
        check_res = _call(srv, "check_world", world=str(world_dir))
        map_path = out_root / "StarlightObservatory_map.png"
        map_res = _call(srv, "map_world", world=str(world_dir), size=768, save_to=str(map_path))

        # 4. Build Vespera's 20-frame expressive avatar (+ copy into world Avatars & contact sheet)
        avatar_path = shared_avatars / "Vespera.png"
        av_res = _call(
            srv,
            "make_character_avatar",
            out=str(avatar_path),
            colors={
                "cloak": "#2e2666",
                "tunic": "#4c3e8e",
                "trim": "#e4bc5c",
                "hair": "#1c1834",
                "skin": "#ecccb6",
                "glow": "#7ee2ff",
                "eyes": "#4ac2f4",
            },
            accessory="lantern",
            overwrite=True,
        )
        # Also place inside the world's Avatars/ folder and inspect via describe_avatar
        (world_avatars / "Vespera.png").write_bytes(avatar_path.read_bytes())
        desc_av = _call(srv, "describe_avatar", path=str(avatar_path), sheet=True)

        # Save the contact sheet preview next to the map
        sheet_path = out_root / "Vespera_avatar_sheet.png"
        for item in desc_av["content"]:
            if item.get("type") == "image":
                sheet_path.write_bytes(base64.b64decode(item["data"]))
                break

    return {
        "out_root": str(out_root),
        "world_dir": str(world_dir),
        "avatar_path": str(avatar_path),
        "map_path": str(map_path),
        "avatar_sheet_path": str(sheet_path),
        "world_report": build_res["structuredContent"],
        "world_problems": check_res["structuredContent"]["problems"],
        "avatar_info": desc_av["structuredContent"],
        "map_summary": map_res["content"][0]["text"],
    }


def main(argv=None) -> int:
    letters.print_every_letter()
    ap = argparse.ArgumentParser(description="Build StarlightObservatory world & Vespera avatar via OpenVChat MCP tools.")
    ap.add_argument("out_root", nargs="?", default=str(originals.default_extract_dir().parent / "demo"),
                    help="Root folder where Worlds/StarlightObservatory and Shared/Avatars/Vespera.png will be created.")
    ap.add_argument("--server", default="localhost", help="Portal target IRC server host (default: localhost).")
    args = ap.parse_args(argv)

    result = build_observatory_and_avatar(args.out_root, server_host=args.server)
    rep = result["world_report"]
    av = result["avatar_info"]
    print(f"World built:  {result['world_dir']}")
    print(f"  things={rep['things']} faces={rep['faces']} walls={rep['walls']} hotlinks={rep['hotlinks']} "
          f"textures={len(rep['textures'])} sounds={len(rep.get('sounds', []))}")
    print(f"  problems={result['world_problems']}")
    print(f"Avatar built: {result['avatar_path']} ({av['colours']} colours, problems={av['problems']})")
    print(f"Map saved:    {result['map_path']}")
    print(f"Sheet saved:  {result['avatar_sheet_path']}")
    return 0 if (not result["world_problems"] and not av["problems"]) else 1


if __name__ == "__main__":
    raise SystemExit(main())
