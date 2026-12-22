"""Command line for vchatfmt. Run "python -m vchatfmt --help" from the python/ folder."""
import argparse
import os
import sys

from . import avatar, hotlinks, letters, obj, originals, palette, png8, vwp, wdb
from ._binary import FormatError


def _kind(path):
    name = os.path.basename(path).lower()
    with open(path, "rb") as f:
        head = f.read(16)
    if head[:4] == wdb.STAMP:
        return "world"
    if head[:8] == png8.SIGNATURE:
        return "avatar"
    if head[:4] == b"RIFF" and head[8:12] == b"PAL ":
        return "palette"
    if name.endswith(".vwp") or head[:1] == b"\x01":
        return "private avatar"
    if name.endswith(".pal"):
        return "palette"
    if name == "hotlinks.txt" or name.endswith(".txt"):
        return "hotlinks"
    return "unknown"


def _describe(path, password):
    kind = _kind(path)
    if kind == "world":
        w = wdb.load(path)
        frames = list(w.walk())
        meshes = sum(len(f.meshes) for f, _ in frames)
        faces = sum(len(m.faces) for f, _ in frames for m in f.meshes)
        named = sorted({f.name for f, _ in frames if f.name.lower() in ("avatar", "camera1")})
        print(f"{path}: world, background {w.background:08x}, {len(w.walls)} walls, "
              f"heights {w.bottom:g} to {w.top:g}, {len(frames)} frames, {meshes} meshes, {faces} faces, "
              f"{len(w.textures())} textures; cameras: {', '.join(named) or 'none'}")
        return w.problems()
    if kind in ("avatar", "private avatar"):
        with open(path, "rb") as f:
            data = f.read()
        if kind == "private avatar" and password is None:
            print(f"{path}: private avatar, signature {vwp.signature(data):04x}; give --password to open it")
            return []
        av = avatar.read(data, password)
        green = av.transparent_indices()
        print(f"{path}: {kind}, {av.image.width} x {av.image.height}, {len(av.image.palette)} colours, "
              f"transparent green at {green or 'nowhere'}")
        return av.problems()
    if kind == "palette":
        with open(path, "rb") as f:
            data = f.read()
        problem = palette.client_problem(data)
        if problem:
            return [problem]
        p = palette.read(data)
        print(f"{path}: palette, pure green at {p.index_of((0, 255, 0)) or 'nowhere'}")
        return []
    if kind == "hotlinks":
        links = hotlinks.load(path)
        print(f"{path}: {len(links)} hotlinks")
        for link in links:
            if link.kind == hotlinks.WEB_LINK:
                print(f"  {link.object}: web link to {link.address}")
            else:
                flags = [n for n, on in (("editable", link.editable), ("walk-in", link.walk_in),
                                         ("enabled", link.enabled)) if on]
                print(f"  {link.object}: portal to {link.channel} on {link.server} ({', '.join(flags) or 'disabled'})")
        return []
    return ["not a file vchatfmt knows"]


def cmd_info(args):
    bad = 0
    for path in args.files:
        try:
            problems = _describe(path, args.password)
        except (FormatError, OSError) as error:
            problems = [str(error)]
        for p in problems:
            print(f"  problem: {p}")
        bad += bool(problems)
    return 1 if bad else 0


def cmd_roundtrip(args):
    bad = 0
    for path in args.files:
        with open(path, "rb") as f:
            data = f.read()
        try:
            same = wdb.read(data).to_bytes() == data
        except FormatError as error:
            print(f"{path}: {error}")
            bad += 1
            continue
        print(f"{path}: {'identical' if same else 'DIFFERENT'}")
        bad += not same
    return 1 if bad else 0


def cmd_obj(args):
    vertices, faces = obj.export(wdb.load(args.world), args.out)
    print(f"wrote {args.out}: {vertices} vertices, {faces} faces")
    return 0


def cmd_tree(args):
    w = wdb.load(args.world)
    for frame, depth in w.walk():
        parts = [frame.name or "(root)"]
        if frame.meshes:
            parts.append(f"{len(frame.meshes)} meshes")
        if frame.lights:
            parts.append(f"{len(frame.lights)} lights")
        if frame.rotation_angle:
            parts.append("spins")
        print("  " * depth + ", ".join(parts))
    return 0


def cmd_sheet(args):
    av = avatar.load(args.avatar, args.password)
    png8.save(av.contact_sheet(), args.out)
    print(f"wrote {args.out}")
    return 0


def cmd_split(args):
    av = avatar.load(args.avatar, args.password)
    os.makedirs(args.folder, exist_ok=True)
    for n, frame in enumerate(av.frames()):
        name = f"{n:02d} {avatar.FRAMES[n]}.png"
        png8.save(frame, os.path.join(args.folder, name))
    print(f"wrote {avatar.FRAME_COUNT} frames to {args.folder}")
    return 0


def cmd_join(args):
    names = sorted(n for n in os.listdir(args.folder) if n.lower().endswith(".png"))
    if len(names) != avatar.FRAME_COUNT:
        print(f"{args.folder} holds {len(names)} PNG files; an avatar needs {avatar.FRAME_COUNT}")
        return 1
    av = avatar.from_frames([png8.load(os.path.join(args.folder, n)) for n in names])
    for p in av.problems():
        print(f"problem: {p}")
    if args.password:
        avatar.save_vwp(av, args.out, args.password)
    else:
        avatar.save_png(av, args.out)
    print(f"wrote {args.out}")
    return 0


def cmd_lock(args):
    av = avatar.load(args.avatar)
    for p in av.problems():
        print(f"problem: {p}")
    avatar.save_vwp(av, args.out, args.password)
    print(f"wrote {args.out}")
    return 0


def cmd_unlock(args):
    with open(args.avatar, "rb") as f:
        png, _ = vwp.decode(f.read(), args.password)
    with open(args.out, "wb") as f:
        f.write(png)
    print(f"wrote {args.out}")
    return 0


def cmd_setup(args):
    """Locate, extract, verify, or open the GUI for V-Chat 2.0 binaries and art."""
    import importlib.util
    gui_script = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "tools", "vchat_setup_gui.py"))
    if os.path.isfile(gui_script):
        spec = importlib.util.spec_from_file_location("vchat_setup_gui", gui_script)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        return mod.main(args.setup_args)
    # Fallback when vchatfmt is installed standalone without tools/
    root = originals.get_configured_root(auto_detect=True)
    if not root:
        print("No V-Chat files configured yet. Set OPENVCHAT_ORIGINALS or configure vchat_root in "
              f"{originals.default_config_path()}.")
        return 1
    rep = originals.scan_originals(root, binaries_dir=originals.get_configured_binaries_dir())
    print(f"V-Chat root: {rep.root} ({len(rep.worlds)} worlds, {rep.avatar_count} avatars, "
          f"{rep.verified_binary_count}/{len(rep.binaries)} verified binaries)")
    return 0


def main(argv=None):
    letters.print_every_letter()
    raw_argv = list(sys.argv[1:] if argv is None else argv)
    if raw_argv and raw_argv[0] == "setup":
        return cmd_setup(argparse.Namespace(setup_args=raw_argv[1:]))

    parser = argparse.ArgumentParser(prog="python -m vchatfmt",
                                     description="Read, check and convert Microsoft V-Chat 2.0 files.")
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("info", help="describe files and list their problems")
    p.add_argument("files", nargs="+")
    p.add_argument("--password", help="password for private avatars")
    p.set_defaults(run=cmd_info)

    p = sub.add_parser("roundtrip", help="check that worlds read and write back byte for byte")
    p.add_argument("files", nargs="+")
    p.set_defaults(run=cmd_roundtrip)

    p = sub.add_parser("tree", help="list a world's frames")
    p.add_argument("world")
    p.set_defaults(run=cmd_tree)

    p = sub.add_parser("obj", help="export a world's geometry as OBJ, for Blender and other tools")
    p.add_argument("world")
    p.add_argument("out")
    p.set_defaults(run=cmd_obj)

    p = sub.add_parser("sheet", help="save an avatar's twenty frames side by side")
    p.add_argument("avatar")
    p.add_argument("out")
    p.add_argument("--password")
    p.set_defaults(run=cmd_sheet)

    p = sub.add_parser("split", help="save an avatar's frames as twenty PNGs")
    p.add_argument("avatar")
    p.add_argument("folder")
    p.add_argument("--password")
    p.set_defaults(run=cmd_split)

    p = sub.add_parser("join", help="build an avatar from twenty 128 x 128 PNGs sharing one palette")
    p.add_argument("folder")
    p.add_argument("out")
    p.add_argument("--password", help="make a private avatar (.vwp) with this password")
    p.set_defaults(run=cmd_join)

    p = sub.add_parser("lock", help="make a private avatar (.vwp) from a public one")
    p.add_argument("avatar")
    p.add_argument("out")
    p.add_argument("--password", required=True)
    p.set_defaults(run=cmd_lock)

    p = sub.add_parser("unlock", help="turn your private avatar back into a PNG (needs its password)")
    p.add_argument("avatar")
    p.add_argument("out")
    p.add_argument("--password", required=True)
    p.set_defaults(run=cmd_unlock)

    p = sub.add_parser("setup", help="GUI / CLI helper to locate, extract, and verify your V-Chat 2.0 files")
    p.add_argument("setup_args", nargs=argparse.REMAINDER)
    p.set_defaults(run=cmd_setup)

    args = parser.parse_args(argv)
    try:
        return args.run(args)
    except (FormatError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
