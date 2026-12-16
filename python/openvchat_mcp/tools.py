"""The tools OpenVChat offers agents: reading, mapping, checking and building worlds, and making avatars."""
import base64
import json
import os

from vchatfmt import avatar, build, image, mapview, vwp, worldfolder
from vchatfmt._binary import FormatError

from .server import ToolError

WORLD = {"type": "string", "description": "A world folder, its Data folder, or its world.wdb file."}


def _result(text, data=None, images=()):
    content = [{"type": "text", "text": text}]
    if data is not None:
        content.append({"type": "text", "text": json.dumps(data, ensure_ascii=False, indent=1)})
    for png in images:
        content.append({"type": "image", "data": base64.b64encode(png).decode("ascii"), "mimeType": "image/png"})
    out = {"content": content}
    if data is not None:
        out["structuredContent"] = data if isinstance(data, dict) else {"items": data}
    return out


def _open(world):
    try:
        return worldfolder.open_world(os.path.expanduser(world))
    except (FormatError, OSError) as error:
        raise ToolError(f"Could not open the world at {world}: {error}")


def _writable(path, overwrite):
    path = os.path.abspath(os.path.expanduser(path))
    if os.path.exists(path) and not overwrite:
        raise ToolError(f"{path} already exists. Pass overwrite: true to replace it.")
    return path


# ---- worlds ----------------------------------------------------------------------------------------

def find_worlds(root):
    root = os.path.expanduser(root)
    if not os.path.isdir(root):
        raise ToolError(f"{root} is not a folder.")
    found = []
    for folder in worldfolder.find_worlds(root):
        try:
            w = worldfolder.open_world(folder)
            d = w.describe(max_objects=0)
            found.append({"name": w.name, "world": folder, "about": (d["about"] or "")[:160],
                          "portals": [p["channel"] for p in d["portals"]], "faces": d["counts"]["faces"]})
        except Exception as error:
            found.append({"name": os.path.basename(folder), "world": folder, "error": str(error)})
    text = f"{len(found)} worlds under {root}." if found else f"No worlds under {root}."
    return _result(text, {"worlds": found})


def describe_world(world, max_objects=60):
    w = _open(world)
    d = w.describe(max_objects=int(max_objects))
    return _result(w.narrate(d), d)


def map_world(world, size=768, save_to=None):
    w = _open(world)
    size = max(128, min(2048, int(size)))
    picture, key = mapview.draw(w, size)
    png = image.to_png(picture, alpha=False)
    if save_to:
        path = os.path.abspath(os.path.expanduser(save_to))
        with open(path, "wb") as f:
            f.write(png)
        key["saved_to"] = path
    lines = [f"Map of {w.name}: north is up, {key['units_per_pixel']} units a pixel, grid every {key['grid_every']} units."]
    lines += [f"{n['number']}: {n['kind']} {n['object']}" + (f" to {n['leads_to']}" if "leads_to" in n else
                                                            f" ({n['address']})") for n in key["numbers"]]
    return _result("\n".join(lines), key, [png])


def check_world(world):
    w = _open(world)
    problems = w.check()
    text = f"{w.name}: no problems." if not problems else f"{w.name}: {len(problems)} problems.\n- " + "\n- ".join(problems)
    return _result(text, {"world": w.folder, "problems": problems})


def build_world(spec, folder, base_dir=None, overwrite=False):
    if isinstance(spec, str):
        try:
            spec = json.loads(spec)
        except ValueError as error:
            raise ToolError(f"spec is not valid JSON: {error}")
    folder = _writable(folder, overwrite)
    base = os.path.abspath(os.path.expanduser(base_dir)) if base_dir else os.getcwd()
    try:
        report = build.build_world(spec, folder, base)
    except (FormatError, OSError, ValueError, TypeError, KeyError) as error:
        raise ToolError(f"The world was not built: {error}")
    w = worldfolder.open_world(folder)
    report["problems"] = w.check()
    text = (f"Built {w.name} in {folder}: {report['things']} things, {report['faces']} faces, "
            f"{report['walls']} walls, {report['hotlinks']} hotlinks.")
    if report["notes"]:
        text += "\nNotes:\n- " + "\n- ".join(report["notes"])
    text += "\n\n" + w.narrate()
    return _result(text, report)


def world_example():
    doc = build.__doc__
    start = doc.index("    {")
    end = doc.index("\n\n", doc.index("    }\n", start))
    example = json.loads("\n".join(line[4:] for line in doc[start:end].splitlines()))
    return _result("A world description for build_world. The guide below says what every field means.\n\n" + doc,
                   {"example": example})


# ---- avatars ---------------------------------------------------------------------------------------

def _avatar(path, password=None):
    try:
        return avatar.load(os.path.expanduser(path), password)
    except (FormatError, OSError) as error:
        raise ToolError(f"Could not open the avatar {path}: {error}")


def _sheet_png(av):
    sheet = av.contact_sheet()
    return image.to_png(image.from_indexed(sheet), alpha=False)


def describe_avatar(path, password=None, sheet=True):
    av = _avatar(path, password)
    with open(os.path.expanduser(path), "rb") as f:
        data = f.read()
    private = vwp.is_private_avatar(data)
    info = {"path": os.path.abspath(path), "private": private, "size": [av.image.width, av.image.height],
            "colours": len(av.image.palette), "problems": av.problems(),
            "frames": list(avatar.FRAMES)}
    text = (f"{'Private' if private else 'Public'} avatar, {len(av.image.palette)} colours. "
            + ("V-Chat will take it." if not info["problems"] else "Problems: " + "; ".join(info["problems"])))
    if sheet:
        text += " The picture shows its twenty frames, five to a row, in file order."
    return _result(text, info, [_sheet_png(av)] if sheet else [])


def make_avatar(pictures, out, password=None, overwrite=False):
    if isinstance(pictures, str):
        pictures = [pictures]
    try:
        pics = [image.load(os.path.expanduser(p), key_green=True) for p in pictures]
        av = avatar.from_pictures(pics)
    except (FormatError, OSError) as error:
        raise ToolError(f"Could not make the avatar: {error}")
    out = _writable(out, overwrite)
    if out.lower().endswith(".vwp"):
        if not password:
            raise ToolError("A private avatar (.vwp) needs a password.")
        try:
            avatar.save_vwp(av, out, password)
        except FormatError as error:
            raise ToolError(str(error))
    else:
        avatar.save_png(av, out)
    info = {"saved_to": out, "colours": len(av.image.palette), "problems": av.problems()}
    how = ("one picture for every frame, so it stands still" if len(pictures) == 1 else "one picture a frame")
    return _result(f"Saved {out} ({how}, {len(av.image.palette)} colours).", info, [_sheet_png(av)])


def lock_avatar(path, out, password, overwrite=False):
    av = _avatar(path)
    out = _writable(out, overwrite)
    try:
        avatar.save_vwp(av, out, password)
    except FormatError as error:
        raise ToolError(str(error))
    return _result(f"Saved the private avatar {out}. It opens only with its password.", {"saved_to": out})


def unlock_avatar(path, out, password, overwrite=False):
    av = _avatar(path, password)
    out = _writable(out, overwrite)
    avatar.save_png(av, out)
    return _result(f"Saved the public avatar {out}.", {"saved_to": out})


def list_gestures():
    actions = {"Wave": "waves", "Happy": "smiles", "Flirt": "flirts", "Shrug": "shrugs", "Sad": "looks sad",
               "Angry": "is angry", "Silly": "does something silly"}
    out = []
    for g in avatar.GESTURES:
        item = {"name": g.name, "lasts_ms": g.length_ms,
                "frames": [avatar.FRAMES[f] for _, f in g.steps]}
        for key, action in actions.items():
            if g.name.lower().startswith(key.lower()):
                item["chat_action"] = action
        out.append(item)
    return _result("V-Chat's gestures. Others see one when its chat action is sent as a /me action, "
                   "such as \"/me waves\".", {"gestures": out})


# ---- the tool table --------------------------------------------------------------------------------

def _tool(name, title, description, properties, required, run, read_only=True, destructive=False):
    return {"name": name, "title": title, "description": description,
            "inputSchema": {"type": "object", "properties": properties, "required": required,
                            "additionalProperties": False},
            "annotations": {"title": title, "readOnlyHint": read_only, "destructiveHint": destructive,
                            "idempotentHint": True, "openWorldHint": False},
            "run": run}


OVERWRITE = {"type": "boolean", "description": "Replace the file or folder if it is already there.", "default": False}

TOOLS = [
    _tool("find_worlds", "Find V-Chat worlds",
          "Lists the V-Chat worlds under a folder (a V-Chat install, its Worlds folder, or anywhere), "
          "with each world's portals.", {"root": {"type": "string", "description": "The folder to search."}},
          ["root"], find_worlds),
    _tool("describe_world", "Describe a world",
          "Says what is in a V-Chat world, in words and as data: its size, where you arrive and which way you "
          "face, its portals and web links with where they are, what spins or animates, and its largest things. "
          "Places use V-Chat's axes: x east, z north, y up; bearings are compass degrees.",
          {"world": WORLD, "max_objects": {"type": "integer", "description": "How many things to list (60).", "default": 60}},
          ["world"], describe_world),
    _tool("map_world", "Map a world",
          "Draws a top-down map of a V-Chat world, north up: walls red, the entry point a yellow arrow, "
          "portals magenta and web links cyan, numbered. Returns the picture and what the numbers mean.",
          {"world": WORLD, "size": {"type": "integer", "description": "Longest side in pixels (768).", "default": 768},
           "save_to": {"type": "string", "description": "Also save the PNG here."}},
          ["world"], map_world),
    _tool("check_world", "Check a world",
          "Lists what V-Chat would have trouble with in a world folder: unreadable hotlinks, missing or badly "
          "sized textures, a missing or rejected palette, missing cameras, portals that cannot be walked into.",
          {"world": WORLD}, ["world"], check_world),
    _tool("world_example", "World description guide",
          "Returns an example world description for build_world and the guide to every field.",
          {}, [], world_example),
    _tool("build_world", "Build a world",
          "Builds a V-Chat world folder from a description: rooms, boxes, floors, panels, columns and portals, "
          "with colours or textures from PNG or GIF files, web links, spins, animated textures, collision walls, "
          "an entry point and an overview camera. Call world_example first for the format.",
          {"spec": {"type": "object", "description": "The world's description (see world_example)."},
           "folder": {"type": "string", "description": "The world folder to write, such as .../Worlds/MyWorld."},
           "base_dir": {"type": "string", "description": "Where texture paths in spec start from."},
           "overwrite": OVERWRITE},
          ["spec", "folder"], build_world, read_only=False),
    _tool("describe_avatar", "Describe an avatar",
          "Opens a V-Chat avatar (.png, or .vwp with its password), says whether V-Chat will take it, and shows "
          "its twenty frames.",
          {"path": {"type": "string"}, "password": {"type": "string", "description": "For a private .vwp avatar."},
           "sheet": {"type": "boolean", "description": "Include the picture of its frames.", "default": True}},
          ["path"], describe_avatar),
    _tool("make_avatar", "Make an avatar",
          "Makes a V-Chat avatar from ordinary PNG or GIF pictures: one picture for all twenty frames, or twenty "
          "pictures in V-Chat's frame order (see list_gestures and describe_avatar for the order). See-through "
          "pixels become V-Chat's transparent green. Saves .png, or .vwp with a password.",
          {"pictures": {"type": "array", "items": {"type": "string"}, "description": "One or twenty picture files."},
           "out": {"type": "string", "description": "Where to save: name.png, or name.vwp for a private avatar."},
           "password": {"type": "string", "description": "Needed for .vwp; no spaces, at most 64 characters."},
           "overwrite": OVERWRITE},
          ["pictures", "out"], make_avatar, read_only=False),
    _tool("lock_avatar", "Make an avatar private",
          "Saves a public .png avatar as a private .vwp avatar that opens only with its password.",
          {"path": {"type": "string"}, "out": {"type": "string"}, "password": {"type": "string"}, "overwrite": OVERWRITE},
          ["path", "out", "password"], lock_avatar, read_only=False),
    _tool("unlock_avatar", "Open a private avatar",
          "Saves a private .vwp avatar as a public .png, given its password.",
          {"path": {"type": "string"}, "out": {"type": "string"}, "password": {"type": "string"}, "overwrite": OVERWRITE},
          ["path", "out", "password"], unlock_avatar, read_only=False),
    _tool("list_gestures", "List gestures",
          "Lists V-Chat's gestures: their frames, how long they last, and the chat action that plays each one.",
          {}, [], list_gestures),
]
