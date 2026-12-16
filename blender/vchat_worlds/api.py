"""The add-on for scripts and agents: plain values in, plain values out.

Anything that can run Python inside Blender can use it: a Blender MCP bridge, the
Python console, or `blender --background --python-expr`.

    from bl_ext.user_default.vchat_worlds import api    # installed as an extension
    api.import_world("C:/V-Chat/Worlds/Lobby")
    api.describe_scene()["objects"][:5]
    api.set_object("Cube", role="NORMAL", spin=30, link="URL", address="https://example.org/")
    api.set_world(background="#101018", top=6)
    report = api.export_world("C:/V-Chat/Worlds/MyWorld")
    api.check_world("C:/V-Chat/Worlds/MyWorld")

Places in describe_scene() are given both in Blender's axes and in V-Chat's
(x east, z north, y up).
"""
import os

import bpy

from . import exporter, importer, space
from .vchatfmt import worldfolder
from .vchatfmt.build import colour_of

OBJECT_FIELDS = ("role", "name", "quality", "spin", "anim_frames", "anim_period", "link", "address", "server",
                 "channel", "description", "editable", "walk_in", "enabled", "reach", "use_destination",
                 "destination", "destination_dir")
WORLD_FIELDS = ("background", "top", "bottom", "use_ambient", "ambient", "sounds_folder", "palette_file",
                "texture_format", "texture_size")


def _wdb_path(path):
    _, _, wdb = worldfolder.resolve(os.path.expanduser(path))
    return wdb


def import_world(path, lights=True):
    """Imports a world (its folder, Data folder or world.wdb). Returns counts and notes."""
    result = importer.import_world(bpy.context, _wdb_path(path), lights)
    return {"counts": result.counts, "notes": result.notes}


def export_world(folder, keep_polygons=True):
    """Exports the scene as a world folder. Returns counts, notes and what V-Chat would find wrong."""
    folder = os.path.abspath(os.path.expanduser(folder))
    result = exporter.export_world(bpy.context, folder, keep_polygons)
    return {"folder": folder, "counts": result.counts, "notes": result.notes,
            "problems": worldfolder.open_world(folder).check()}


def describe_scene():
    """The scene's V-Chat settings and every object's role, place and V-Chat settings."""
    s = bpy.context.scene.vchat
    bpy.context.view_layer.update()          # so world matrices are current after an import or a move
    objects = []
    for obj in bpy.context.scene.objects:
        v = obj.vchat
        loc = obj.matrix_world.translation
        item = {"object": obj.name, "type": obj.type, "role": exporter.role_of(obj),
                "vchat_name": exporter.own_name(obj), "blender_location": [round(c, 3) for c in loc],
                "vchat_place": [round(c, 3) for c in space.point(loc)]}
        if obj.type in exporter.GEOMETRY:
            item["drawing"] = v.quality
        if v.spin:
            item["spin_tenths_of_degree"] = v.spin
        if v.anim_frames:
            item["animated"] = {"frames": v.anim_frames, "hundredths_each": v.anim_period}
        if v.link == "URL":
            item["link"] = {"url": v.address, "description": v.description}
        elif v.link == "PORTAL":
            item["portal"] = {"server": v.server, "channel": v.channel, "description": v.description,
                              "walk_in": v.walk_in, "enabled": v.enabled}
        objects.append(item)
    return {"world": {"background": "#%02x%02x%02x" % tuple(round(c * 255) for c in s.background),
                      "height_limits": {"bottom": s.bottom, "top": s.top},
                      "ambient": ("#%02x%02x%02x" % tuple(round(c * 255) for c in s.ambient)) if s.use_ambient else None,
                      "about": s.about.as_string() if s.about else None,
                      "texture_format": s.texture_format, "texture_size": int(s.texture_size)},
            "objects": objects}


def _colour(value):
    c = colour_of(value)
    if c is None:
        raise ValueError(f"{value!r} is not a colour like #ff8000")
    return tuple(x / 255 for x in c)


def set_world(**settings):
    """Changes the scene's V-Chat settings: background, top, bottom, ambient (a colour or None), about (text),
    sounds_folder, palette_file, texture_format ("GIF" or "PNG"), texture_size (128, 256 or 512)."""
    s = bpy.context.scene.vchat
    for key, value in settings.items():
        if key == "background":
            s.background = _colour(value)
        elif key == "ambient":
            s.use_ambient = value is not None
            if value is not None:
                s.ambient = _colour(value)
        elif key == "about":
            text = s.about or bpy.data.texts.new("about.txt")
            text.clear()
            text.write(str(value))
            s.about = text
        elif key == "texture_size":
            s.texture_size = str(int(value))
        elif key in WORLD_FIELDS:
            setattr(s, key, value)
        else:
            raise ValueError(f"unknown world setting {key}; use one of {', '.join(WORLD_FIELDS + ('about',))}")
    return describe_scene()["world"]


def set_object(name, **settings):
    """Changes an object's V-Chat settings: role (AUTO, NORMAL, ENTRY, OVERVIEW, WALL, WALLS, TOP, BOTTOM,
    LIGHT, IGNORE), name, quality (UNLIT, FLAT, GOURAUD, WIRE), spin, anim_frames, anim_period, link (NONE,
    URL, PORTAL), address, server, channel, description, editable, walk_in, enabled, reach, destination."""
    obj = bpy.data.objects.get(name)
    if obj is None:
        raise ValueError(f"no object named {name}")
    v = obj.vchat
    for key, value in settings.items():
        if key not in OBJECT_FIELDS:
            raise ValueError(f"unknown object setting {key}; use one of {', '.join(OBJECT_FIELDS)}")
        if key == "destination" and value is not None:
            v.use_destination = True
        setattr(v, key, value.upper() if key in ("role", "quality", "link") and isinstance(value, str) else value)
    return [o for o in describe_scene()["objects"] if o["object"] == obj.name][0]


def describe_world(path):
    """What is in a world folder on disk, in words and as data (no Blender scene needed)."""
    w = worldfolder.open_world(os.path.expanduser(path))
    d = w.describe()
    return {"text": w.narrate(d), "data": d}


def check_world(path):
    """What V-Chat would have trouble with in a world folder on disk."""
    return worldfolder.open_world(os.path.expanduser(path)).check()
