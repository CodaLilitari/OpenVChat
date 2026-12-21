#!/usr/bin/env python3
"""Cross-checks C++ libvchat (vchat_tool) against Python vchatfmt byte-for-byte."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
PYTHON_ROOT = os.path.abspath(os.path.join(HERE, "..", "..", "python"))
sys.path.insert(0, PYTHON_ROOT)

from vchatfmt import avatar, chatproto, gif, hotlinks, palette, png8, vwp, wdb  # noqa: E402


def fnv64(data: bytes) -> int:
    h = 14695981039346656037
    for b in data:
        h ^= b
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def run_tool(tool, *args):
    res = subprocess.run([tool, *args], capture_output=True, text=True, check=True)
    return res.stdout.strip()


def check_synthetic(tool):
    # 1. Gesture timeline table matches byte-for-byte
    cpp_tl = bytes.fromhex(run_tool(tool, "timeline"))
    py_tl = avatar.timeline_bytes()
    assert cpp_tl == py_tl, f"timeline mismatch: {len(cpp_tl)} vs {len(py_tl)}"

    # 2. chatproto Place CTCP wire bytes match byte-for-byte
    for x, y, z, h in [(0.0, 1.5, -2.25, 64), (12.5, 0.0, 0.0, 0), (-100.25, 3.5, 99.75, 255)]:
        cpp_wire = bytes.fromhex(run_tool(tool, "chatproto-place", str(x), str(y), str(z), str(h)))
        py_wire = chatproto.ctcp(chatproto.CTCP_TAG, chatproto.encode_place(chatproto.Place(x, y, z, h)))
        assert cpp_wire == py_wire, f"place wire mismatch for {(x, y, z, h)}"

    # 3. chatproto Private Avatar CTCP wire bytes match byte-for-byte
    cpp_priv = bytes.fromhex(run_tool(
        tool, "chatproto-priv-avatar", "Secret.vwp", "16777343", "6622", "Vespera", "#V-ChatLobby", "2a63"))
    py_priv = chatproto.ctcp(
        chatproto.CTCP_TAG,
        chatproto.encode_avatar(
            chatproto.AvatarNote("Secret.vwp", 16777343, 6622, True),
            nick="Vespera", channel="#V-ChatLobby", key=bytes([0x2A, 0x63])))
    assert cpp_priv == py_priv, "private avatar wire mismatch"

    with tempfile.TemporaryDirectory() as tmp:
        # 4. Synthetic WDB round-trip matches Python byte-for-byte
        mesh = wdb.Mesh(
            vertices=[(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)],
            normals=[(0, 0, -1)],
            faces=[wdb.Face([0, 1, 2], [0, 0, 0], surface=0, flags=wdb.WRAP_U)],
            quality=wdb.QUALITY_GOURAUD,
            uvs=[(0, 1), (1, 1), (1, 0), (0, 0)],
            vertex_colours=[0xFFFFFFFF] * 4,
            surfaces=[wdb.Surface(texture="floor.gif")],
        )
        world = wdb.World(
            background=0xFF102030,
            walls=[wdb.Wall(-5, -5, 5, -5)],
            top=9.5, bottom=-1.25,
            root=wdb.Frame(children=[wdb.Frame(name="avatar"), wdb.Frame(name="box", meshes=[mesh])]),
        )
        wdb_in = os.path.join(tmp, "in.wdb")
        wdb_out = os.path.join(tmp, "out.wdb")
        world.save(wdb_in)
        run_tool(tool, "wdb-rt", wdb_in, wdb_out)
        assert open(wdb_in, "rb").read() == open(wdb_out, "rb").read(), "synthetic wdb mismatch"

        # 5. Synthetic VWP encode + signature matches Python byte-for-byte
        png_in = os.path.join(tmp, "payload.png")
        vwp_out = os.path.join(tmp, "out.vwp")
        payload = bytes(range(256)) * 20
        open(png_in, "wb").write(payload)
        cpp_sig = int(run_tool(tool, "vwp-encode", png_in, "Secret-123", "12345", vwp_out))
        py_vwp = vwp.encode(payload, "Secret-123", key=vwp.key_from_tick(12345))
        assert open(vwp_out, "rb").read() == py_vwp, "synthetic vwp mismatch"
        assert cpp_sig == vwp.signature(py_vwp), "vwp signature mismatch"

        # 6. Synthetic Palette round-trip matches Python byte-for-byte
        pal_in = os.path.join(tmp, "world.pal")
        pal_out = os.path.join(tmp, "world_out.pal")
        pal = palette.Palette([(i, 255 - i, i // 2) for i in range(256)], trailing=b"offl" + bytes(12))
        pal.save(pal_in)
        run_tool(tool, "pal-rt", pal_in, pal_out)
        assert open(pal_in, "rb").read() == open(pal_out, "rb").read(), "synthetic palette mismatch"

        # 7. Synthetic Hotlinks matches Python write output
        hl_in = os.path.join(tmp, "hotlinks.txt")
        hl_out = os.path.join(tmp, "hotlinks_out.txt")
        sample_hl = [
            hotlinks.Hotlink("door01", hotlinks.PORTAL, server="irc.example.org", channel="#Lobby",
                             description="Back to lobby", editable=True, walk_in=False, enabled=True,
                             reach=10000.0, destination=(1.0, 2.0, 3.0, 0.0, 0.0, 1.0)),
            hotlinks.Hotlink("sign", hotlinks.WEB_LINK, address="http://example.org", description="Hi, world"),
        ]
        hotlinks.save(sample_hl, hl_in)
        run_tool(tool, "hotlinks-rt", hl_in, hl_out)
        assert hotlinks.load(hl_out) == sample_hl, "synthetic hotlinks mismatch"

        # 8. Synthetic GIF decoded pixels & palette match Python
        img = png8.IndexedImage(8, 6, bytearray((i * 5) % 4 for i in range(48)),
                                [(0, 255, 0), (255, 0, 0), (0, 0, 255), (255, 255, 255)])
        gif_in = os.path.join(tmp, "tex.gif")
        gif.save(img, gif_in)
        out = run_tool(tool, "gif-dump", gif_in).splitlines()
        py_g = gif.load(gif_in)
        pal_bytes = b"".join(bytes(c) for c in py_g.palette)
        assert out[0] == f"{py_g.width} {py_g.height} {len(py_g.palette)} none"
        assert out[1] == f"{fnv64(bytes(py_g.pixels))} {fnv64(pal_bytes)}"


def check_originals(tool):
    root = os.environ.get("OPENVCHAT_ORIGINALS")
    if not root:
        print("cross_check: synthetic OK (OPENVCHAT_ORIGINALS not set)")
        return
    counts = {"wdb": 0, "pal": 0, "hotlinks": 0, "avatar": 0, "gif": 0, "vwp": 0}
    with tempfile.TemporaryDirectory() as tmp:
        out_path = os.path.join(tmp, "rt.bin")
        for folder, _, names in os.walk(root, followlinks=True):
            for name in sorted(names):
                path = os.path.join(folder, name)
                low = name.lower()
                lowp = path.lower()
                if low.endswith(".wdb"):
                    run_tool(tool, "wdb-rt", path, out_path)
                    orig = open(path, "rb").read()
                    assert open(out_path, "rb").read() == orig, f"wdb byte mismatch: {path}"
                    counts["wdb"] += 1
                elif low == "world.pal":
                    orig = open(path, "rb").read()
                    if palette.client_problem(orig) is None:
                        run_tool(tool, "pal-rt", path, out_path)
                        assert open(out_path, "rb").read() == orig, f"pal byte mismatch: {path}"
                        counts["pal"] += 1
                elif low == "hotlinks.txt":
                    run_tool(tool, "hotlinks-rt", path, out_path)
                    assert hotlinks.load(out_path) == hotlinks.load(path), f"hotlinks mismatch: {path}"
                    counts["hotlinks"] += 1
                elif low.endswith(".png") and "avatar" in lowp:
                    out = run_tool(tool, "png-dump", path).split()
                    py_img = png8.load(path)
                    pal_bytes = b"".join(bytes(c) for c in py_img.palette)
                    assert out == [str(py_img.width), str(py_img.height), str(len(py_img.palette)),
                                   str(fnv64(bytes(py_img.pixels))), str(fnv64(pal_bytes))], f"png mismatch: {path}"
                    counts["avatar"] += 1
                    if counts["vwp"] < 15:
                        tick = 1000 + counts["vwp"]
                        pw = f"pass{counts['vwp']}"
                        cpp_sig = int(run_tool(tool, "vwp-encode", path, pw, str(tick), out_path))
                        py_vwp = vwp.encode(open(path, "rb").read(), pw, key=vwp.key_from_tick(tick))
                        assert open(out_path, "rb").read() == py_vwp, f"vwp mismatch: {path}"
                        assert cpp_sig == vwp.signature(py_vwp), f"vwp sig mismatch: {path}"
                        counts["vwp"] += 1
                elif low.endswith(".gif") and counts["gif"] < 100:
                    out = run_tool(tool, "gif-dump", path).splitlines()
                    py_g = gif.load(path)
                    pal_bytes = b"".join(bytes(c) for c in py_g.palette)
                    tr = "none" if py_g.transparent is None else str(py_g.transparent)
                    assert out[0] == f"{py_g.width} {py_g.height} {len(py_g.palette)} {tr}", f"gif hdr mismatch: {path}"
                    assert out[1] == f"{fnv64(bytes(py_g.pixels))} {fnv64(pal_bytes)}", f"gif px mismatch: {path}"
                    counts["gif"] += 1
    assert counts["wdb"] or counts["avatar"], f"no V-Chat files under OPENVCHAT_ORIGINALS={root}"
    print(f"cross_check: synthetic + originals PASS {counts}")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: cross_check.py <path/to/vchat_tool>")
    check_synthetic(sys.argv[1])
    check_originals(sys.argv[1])
