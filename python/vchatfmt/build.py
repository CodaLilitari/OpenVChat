"""Builds a V-Chat world folder from a plain description, with no 3D tools needed.

The description is a dict, as JSON gives it. Places use V-Chat's axes: x east,
z north, y up, in metres more or less (an avatar stands about 1.8 high).
Bearings are compass degrees: 0 north, 90 east.

    {
      "about": "House Kiralv. Mind the cat.",
      "background": "#101018",
      "ambient": "#909090",
      "textures": {"stone": "pictures/stone.png", "logo": "pictures/logo.gif"},
      "entry": {"at": [0, -6], "facing": 0},
      "things": [
        {"kind": "room", "name": "hall", "size": [16, 5, 14], "floor": "stone", "walls": "#5a3a2a",
         "ceiling": "#202028", "tile": 2},
        {"kind": "box", "name": "altar", "at": [0, 0, 4], "size": [2, 1, 1], "surface": "#c0c0c0", "solid": true},
        {"kind": "panel", "name": "banner", "at": [0, 1.5, 6.9], "size": [3, 2], "facing": 180,
         "surface": "logo", "link": {"url": "https://example.org/", "description": "Our page"}},
        {"kind": "column", "name": "spin0100", "at": [-5, 0, 0], "radius": 0.4, "height": 3, "spin": 10},
        {"kind": "portal", "name": "portal01", "at": [7.5, 0, 0], "size": [1.6, 2.6], "facing": 270,
         "surface": "#8000ff", "server": "irc.example.org", "channel": "#Lobby", "walk_in": true}
      ]
    }

Kinds of thing:

- room: a hollow box seen from inside. size [east-west, height, north-south]; at is
  the middle of its floor. floor, walls and ceiling each take a surface, or null for
  none. Its walls block avatars unless "solid" is false.
- box: a solid box. size as for a room; at is the middle of its bottom.
- floor: a flat rectangle. size [east-west, north-south]; at is its middle.
- panel: an upright rectangle, such as a sign or a picture. size [width, height]; at
  is the middle of its bottom edge; facing is the bearing its front looks toward.
  Both sides show unless "two_sided" is false.
- column: an upright prism. radius, height and "sides" (12 if not given).
- dome: a hemisphere or vaulted dome (seen from inside when "inward": true, great for
  sky-domes and observatories). radius, height (default radius), rings (6), sides (16).
- sphere: a UV-mapped globe or glowing orb. radius, rings (8), sides (16).
- pyramid: a tapered spire or obelisk. radius, height, sides (4).
- ring: a 3D torus/armillary ring. major_radius, minor_radius, segments (20),
  tube_segments (8), tilt (degrees around X).
- arch: a 3D architectural archway. width, height, depth, thickness, segments (8), facing.
- light: a world light (point, directional, spot, parallel_point). color, at, direction.
- portal: a panel (or a box, with a size of three numbers) that takes avatars to
  another channel: server, channel, description, walk_in. Walking in works only for
  names that are portal and a digit; the builder names it so if needed.

Every thing can also have:

- name: what V-Chat calls it, and what hotlinks use.
- surface: a texture's name from "textures", or a colour such as "#ff8000". Faces
  of a box or column can differ: "top" and "sides".
- tile: metres per repeat of the texture. Without it, a texture is stretched once
  across each face.
- turn: a bearing to turn the thing to (rooms, boxes and columns).
- spin: degrees per update to turn about its upright axis; -1.5 turns the other way.
- animated: {"frames": n, "seconds_each": s}, for a texture that holds n frames
  stacked top to bottom.
- solid: true makes boxes, panels, columns and portals block avatars (rooms always
  do unless false).
- link: {"url": ..., "description": ...} makes it a web link.
- drawing: "unlit" (as most V-Chat worlds), "lit", "smooth" or "wire".

The world as a whole takes about, background, ambient (or null), textures, entry
{at: [x, z] or [x, y, z], facing}, overview {at, look_at} or "auto", limits
{bottom, top}, walls [[x1, z1, x2, z2], ...] and "texture_size" (largest texture
side, 256 if not given).

V-Chat's camera is the avatar's eye. An entry given as [x, z] is put at eye height,
1.6 above the lowest room floor, and the height limits bound the eye: by default
from 1.5 above that floor to just under the highest ceiling.
"""
import math
import os
import re

import shutil

from . import gif, hotlinks, image, letters, palette as vpalette, procedural, quantize, wdb
from ._binary import FormatError

PORTAL = re.compile(r"^portal\d", re.IGNORECASE)
EYE = 1.6                   # eye height above the floor
DRAWING = {"unlit": wdb.QUALITY_UNLIT, "lit": wdb.QUALITY_FLAT, "flat": wdb.QUALITY_FLAT,
           "smooth": wdb.QUALITY_GOURAUD, "wire": wdb.QUALITY_WIREFRAME}


def colour_of(value):
    """(r, g, b) from "#rrggbb", "rrggbb" or [r, g, b]; None if it is not a colour."""
    if isinstance(value, (list, tuple)) and len(value) == 3:
        return tuple(max(0, min(255, int(v))) for v in value)
    if isinstance(value, str) and re.fullmatch(r"#?[0-9a-fA-F]{6}", value):
        v = value.lstrip("#")
        return int(v[0:2], 16), int(v[2:4], 16), int(v[4:6], 16)
    return None


def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _norm(v):
    length = math.sqrt(_dot(v, v)) or 1.0
    return (v[0] / length, v[1] / length, v[2] / length)


def _turn(bearing_degrees):
    """The rows of a turn to a bearing about the upright axis (Direct3D row vectors)."""
    b = math.radians(bearing_degrees)
    c, s = math.cos(b), math.sin(b)
    return ((c, 0.0, -s), (0.0, 1.0, 0.0), (s, 0.0, c))


def _place(rows, at):
    (r0, r1, r2) = rows
    return (r0[0], r0[1], r0[2], 0.0, r1[0], r1[1], r1[2], 0.0, r2[0], r2[1], r2[2], 0.0,
            float(at[0]), float(at[1]), float(at[2]), 1.0)


def _to_world(rows, at, p):
    return (p[0] * rows[0][0] + p[1] * rows[1][0] + p[2] * rows[2][0] + at[0],
            p[0] * rows[0][1] + p[1] * rows[1][1] + p[2] * rows[2][1] + at[1],
            p[0] * rows[0][2] + p[1] * rows[1][2] + p[2] * rows[2][2] + at[2])


def look_rows(forward, up=(0.0, 1.0, 0.0)):
    """Rows of a frame whose +z looks along forward, with +y as near up as it can be."""
    z = _norm(forward)
    x = _cross(up, z)
    if _dot(x, x) < 1e-9:                       # looking straight up or down: north is up on screen
        x = _cross((0.0, 0.0, 1.0), z) if z[1] < 0 else _cross((0.0, 0.0, -1.0), z)
    x = _norm(x)
    y = _cross(z, x)
    return (x, y, z)


class Builder:
    def __init__(self, spec, base_dir="."):
        if not isinstance(spec, dict):
            raise FormatError("a world description is a JSON object")
        self.spec = spec
        self.base_dir = base_dir
        self.notes = []
        self.textures = {}          # name -> {"path", "file", "frames"}
        self.walls = []
        self.links = []
        self.names = set()
        self.portal_count = 0
        self.floor_heights, self.ceilings = [], []
        self.extent = [math.inf, -math.inf, math.inf, -math.inf]
        for name, source in (spec.get("textures") or {}).items():
            path = source if os.path.isabs(source) else os.path.join(base_dir, source)
            if not os.path.isfile(path):
                raise FormatError(f"texture {name}: no file at {path}")
            self.textures[name] = {"path": path, "file": None, "frames": 1}

    # ---- surfaces ----------------------------------------------------------------------------------

    def surface(self, value, frames=1, what="surface"):
        """A wdb.Surface for a texture name or a colour; None for null."""
        if value is None:
            return None
        if isinstance(value, str) and value in self.textures:
            t = self.textures[value]
            if frames > 1:
                t["frames"] = max(t["frames"], frames)
            if t["file"] is None:
                base = re.sub(r'[<>:"/\\|?*\x00-\x1f ]+', "_", value)[:60] or "texture"
                t["file"] = base + ".gif"
            return wdb.Surface(colour=0xFFFFFFFF, texture=t["file"])
        c = colour_of(value)
        if c is None:
            raise FormatError(f"{what}: {value!r} is neither a texture in \"textures\" nor a colour like #ff8000")
        return wdb.Surface(colour=0xFF000000 | (c[0] << 16) | (c[1] << 8) | c[2])

    # ---- faces -------------------------------------------------------------------------------------

    @staticmethod
    def quad(mesh, corners, outward, up, surface_index, tile=None, size=None):
        """Adds a four-cornered face whose front looks along outward, texture upright along up."""
        p0, p1, p2 = corners[0], corners[1], corners[2]
        if _dot(_cross(_sub(p1, p0), _sub(p2, p0)), outward) < 0:
            corners = corners[::-1]
        centre = tuple(sum(p[k] for p in corners) / len(corners) for k in range(3))
        right = _norm(_cross(up, (-outward[0], -outward[1], -outward[2])))
        up = _norm(up)
        width = max(_dot(_sub(p, centre), right) for p in corners) * 2 or 1.0
        height = max(_dot(_sub(p, centre), up) for p in corners) * 2 or 1.0
        su, sv = (width / tile, height / tile) if tile else (1.0, 1.0)
        flags = (wdb.WRAP_U if su > 1.0 + 1e-6 else 0) | (wdb.WRAP_V if sv > 1.0 + 1e-6 else 0)
        n_index = len(mesh.normals)
        mesh.normals.append(_norm(outward))
        face = wdb.Face(vertices=[], normals=[], surface=surface_index, flags=flags)
        for p in corners:
            d = _sub(p, centre)
            u = (_dot(d, right) / width + 0.5) * su
            v = (_dot(d, up) / height + 0.5) * sv
            face.vertices.append(len(mesh.vertices))
            face.normals.append(n_index)
            mesh.vertices.append(tuple(float(c) for c in p))
            mesh.uvs.append((u, v))
            mesh.vertex_colours.append(0xFFFFFFFF)
        mesh.faces.append(face)

    def polygon(self, mesh, corners, outward, surface_index):
        """A flat face of any number of corners (a column's top), texture laid flat, north up."""
        p0, p1, p2 = corners[0], corners[1], corners[2]
        if _dot(_cross(_sub(p1, p0), _sub(p2, p0)), outward) < 0:
            corners = corners[::-1]
        xs, zs = [p[0] for p in corners], [p[2] for p in corners]
        w, d = (max(xs) - min(xs)) or 1.0, (max(zs) - min(zs)) or 1.0
        n_index = len(mesh.normals)
        mesh.normals.append(_norm(outward))
        face = wdb.Face(vertices=[], normals=[], surface=surface_index)
        for p in corners:
            face.vertices.append(len(mesh.vertices))
            face.normals.append(n_index)
            mesh.vertices.append(tuple(float(c) for c in p))
            mesh.uvs.append(((p[0] - min(xs)) / w, (p[2] - min(zs)) / d))
            mesh.vertex_colours.append(0xFFFFFFFF)
        mesh.faces.append(face)

    # ---- things ------------------------------------------------------------------------------------

    def numbers(self, thing, key, count, default=None):
        value = thing.get(key, default)
        if value is None:
            raise FormatError(f"{thing.get('name') or thing.get('kind')}: needs {key}")
        if isinstance(value, (int, float)) and count == 1:
            return float(value)
        if not isinstance(value, (list, tuple)) or len(value) != count:
            raise FormatError(f"{thing.get('name') or thing.get('kind')}: {key} should be {count} numbers")
        return [float(v) for v in value]

    def wall(self, a, b):
        if (a[0] - b[0]) ** 2 + (a[2] - b[2]) ** 2 > 1e-10:
            self.walls.append(wdb.Wall(a[0], a[2], b[0], b[2]))

    def grow(self, p):
        e = self.extent
        e[0], e[1], e[2], e[3] = min(e[0], p[0]), max(e[1], p[0]), min(e[2], p[2]), max(e[3], p[2])

    def thing(self, thing, index):
        kind = str(thing.get("kind", "")).lower()
        name = str(thing.get("name") or f"{kind or 'thing'}{index + 1:02d}")
        frames = 1
        anim = thing.get("animated")
        if anim:
            frames = max(2, min(99, int(anim.get("frames", 2))))
            hundredths = max(1, min(99, int(round(float(anim.get("seconds_each", 0.1)) * 100))))
            name = "anim%02d%02d" % (frames, hundredths) + re.sub(r"^anim\d{4}", "", name, flags=re.IGNORECASE)
        link, portal = thing.get("link"), None
        if kind == "portal":
            portal = thing
            if thing.get("walk_in", True) and not PORTAL.match(name):
                self.portal_count += 1
                new = "portal%02d" % self.portal_count
                while new.lower() in self.names:
                    self.portal_count += 1
                    new = "portal%02d" % self.portal_count
                if anim:
                    self.notes.append(
                        f"{name} is named {new} (walk-in portals cannot also carry an ANIMffpp prefix; "
                        f"use a separate animated panel beside it for multi-frame portal effects)"
                    )
                    frames = 1
                else:
                    self.notes.append(f"{name} is named {new}, since walking in needs a name like that")
                name = new
        if name.lower() in self.names and (link or portal):
            self.notes.append(f"two things are named {name}; hotlinks reach only the first")
        self.names.add(name.lower())
        at = self.numbers(thing, "at", 3, [0, 0, 0])
        turn = float(thing.get("turn", 0.0))
        rows = _turn(turn)
        mesh = wdb.Mesh(quality=DRAWING.get(str(thing.get("drawing", "unlit")).lower(), wdb.QUALITY_UNLIT))
        surfaces = []

        def slot(value, what):
            s = self.surface(value, frames, f"{name}: {what}")
            if s is None:
                return None
            for i, have in enumerate(surfaces):
                if (have.colour, have.texture) == (s.colour, s.texture):
                    return i
            surfaces.append(s)
            return len(surfaces) - 1

        tile = thing.get("tile")
        tile = float(tile) if tile else None
        solid = thing.get("solid")
        world = lambda p: _to_world(rows, at, p)          # noqa: E731
        if kind == "room":
            w, h, d = self.numbers(thing, "size", 3)
            x, z = w / 2, d / 2
            floor = slot(thing.get("floor", "#808080"), "floor")
            walls = slot(thing.get("walls", "#a0a0a0"), "walls")
            ceiling = slot(thing.get("ceiling"), "ceiling")
            if floor is not None:
                self.quad(mesh, [(-x, 0, -z), (x, 0, -z), (x, 0, z), (-x, 0, z)], (0, 1, 0), (0, 0, 1), floor, tile)
            if ceiling is not None:
                self.quad(mesh, [(-x, h, -z), (x, h, -z), (x, h, z), (-x, h, z)], (0, -1, 0), (0, 0, 1), ceiling, tile)
            if walls is not None:
                for a, b, inward in (((-x, -z), (x, -z), (0, 0, 1)), ((x, -z), (x, z), (-1, 0, 0)),
                                     ((x, z), (-x, z), (0, 0, -1)), ((-x, z), (-x, -z), (1, 0, 0))):
                    self.quad(mesh, [(a[0], 0, a[1]), (b[0], 0, b[1]), (b[0], h, b[1]), (a[0], h, a[1])],
                              inward, (0, 1, 0), walls, tile)
            if solid is not False:
                corners = [world((-x, 0, -z)), world((x, 0, -z)), world((x, 0, z)), world((-x, 0, z))]
                for i in range(4):
                    self.wall(corners[i], corners[(i + 1) % 4])
            self.floor_heights.append(at[1])
            self.ceilings.append(at[1] + h)
            for p in ((-x, 0, -z), (x, 0, z), (x, 0, -z), (-x, 0, z)):
                self.grow(world(p))
        elif kind == "box" or (kind == "portal" and isinstance(thing.get("size"), list) and len(thing["size"]) == 3):
            w, h, d = self.numbers(thing, "size", 3)
            x, z = w / 2, d / 2
            sides = slot(thing.get("sides", thing.get("surface", "#a0a0a0")), "sides")
            top = slot(thing.get("top", thing.get("surface", "#a0a0a0")), "top")
            bottom = slot(thing.get("bottom", thing.get("surface", "#a0a0a0")), "bottom")
            self.quad(mesh, [(-x, h, -z), (x, h, -z), (x, h, z), (-x, h, z)], (0, 1, 0), (0, 0, 1), top, tile)
            self.quad(mesh, [(-x, 0, -z), (x, 0, -z), (x, 0, z), (-x, 0, z)], (0, -1, 0), (0, 0, 1), bottom, tile)
            for a, b, out in (((-x, -z), (x, -z), (0, 0, -1)), ((x, -z), (x, z), (1, 0, 0)),
                              ((x, z), (-x, z), (0, 0, 1)), ((-x, z), (-x, -z), (-1, 0, 0))):
                self.quad(mesh, [(a[0], 0, a[1]), (b[0], 0, b[1]), (b[0], h, b[1]), (a[0], h, a[1])],
                          out, (0, 1, 0), sides, tile)
            corners = [world((-x, 0, -z)), world((x, 0, -z)), world((x, 0, z)), world((-x, 0, z))]
            if solid:
                for i in range(4):
                    self.wall(corners[i], corners[(i + 1) % 4])
            for p in corners:
                self.grow(p)
        elif kind == "floor":
            w, d = self.numbers(thing, "size", 2)
            x, z = w / 2, d / 2
            s = slot(thing.get("surface", "#808080"), "surface")
            self.quad(mesh, [(-x, 0, -z), (x, 0, -z), (x, 0, z), (-x, 0, z)], (0, 1, 0), (0, 0, 1), s, tile)
            if thing.get("two_sided"):
                self.quad(mesh, [(-x, 0, -z), (x, 0, -z), (x, 0, z), (-x, 0, z)], (0, -1, 0), (0, 0, 1), s, tile)
            for p in ((-x, 0, -z), (x, 0, z)):
                self.grow(world(p))
        elif kind in ("panel", "portal"):
            w, h = self.numbers(thing, "size", 2)
            rows = _turn(float(thing.get("facing", 180.0)))
            world = lambda p: _to_world(rows, at, p)          # noqa: E731
            x = w / 2
            s = slot(thing.get("surface", "#a0a0a0"), "surface")
            self.quad(mesh, [(-x, 0, 0), (x, 0, 0), (x, h, 0), (-x, h, 0)], (0, 0, 1), (0, 1, 0), s, tile)
            if thing.get("two_sided", True):
                self.quad(mesh, [(-x, 0, 0), (x, 0, 0), (x, h, 0), (-x, h, 0)], (0, 0, -1), (0, 1, 0), s, tile)
            a, b = world((-x, 0, 0)), world((x, 0, 0))
            if solid:
                self.wall(a, b)
            self.grow(a)
            self.grow(b)
        elif kind == "column":
            r = self.numbers(thing, "radius", 1)
            h = self.numbers(thing, "height", 1)
            n = max(3, min(64, int(thing.get("sides", 12))))
            sides = slot(thing.get("sides_surface", thing.get("surface", "#a0a0a0")), "sides")
            top = slot(thing.get("top", thing.get("surface", "#a0a0a0")), "top")
            ring = [(r * math.sin(2 * math.pi * i / n), r * math.cos(2 * math.pi * i / n)) for i in range(n)]
            for i in range(n):
                a, b = ring[i], ring[(i + 1) % n]
                mid = ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
                self.quad(mesh, [(a[0], 0, a[1]), (b[0], 0, b[1]), (b[0], h, b[1]), (a[0], h, a[1])],
                          _norm((mid[0], 0, mid[1])), (0, 1, 0), sides, tile)
            self.polygon(mesh, [(p[0], h, p[1]) for p in ring], (0, 1, 0), top)
            if solid:
                pts = [world((p[0], 0, p[1])) for p in ring]
                for i in range(n):
                    self.wall(pts[i], pts[(i + 1) % n])
            for p in ring:
                self.grow(world((p[0], 0, p[1])))
        elif kind == "dome":
            r = self.numbers(thing, "radius", 1)
            h = float(thing.get("height", r))
            rings = max(2, min(16, int(thing.get("rings", 6))))
            sides = max(4, min(32, int(thing.get("sides", 16))))
            inward = bool(thing.get("inward", True))
            s = slot(thing.get("surface", "#101838"), "surface")
            sign = -1.0 if inward else 1.0
            for ri in range(rings):
                phi0 = (0.5 * math.pi) * (ri / float(rings))
                phi1 = (0.5 * math.pi) * ((ri + 1) / float(rings))
                r0, y0 = r * math.cos(phi0), h * math.sin(phi0)
                r1, y1 = r * math.cos(phi1), h * math.sin(phi1)
                for si in range(sides):
                    t0 = 2.0 * math.pi * (si / float(sides))
                    t1 = 2.0 * math.pi * ((si + 1) / float(sides))
                    p00 = (r0 * math.sin(t0), y0, r0 * math.cos(t0))
                    p10 = (r0 * math.sin(t1), y0, r0 * math.cos(t1))
                    p11 = (r1 * math.sin(t1), y1, r1 * math.cos(t1))
                    p01 = (r1 * math.sin(t0), y1, r1 * math.cos(t0))
                    tm = 0.5 * (t0 + t1)
                    pm = 0.5 * (phi0 + phi1)
                    out = _norm((sign * math.cos(pm) * math.sin(tm), sign * math.sin(pm), sign * math.cos(pm) * math.cos(tm)))
                    if ri == rings - 1:
                        corners = [p00, p10, (0.0, h, 0.0)]
                        if _dot(_cross(_sub(corners[1], corners[0]), _sub(corners[2], corners[0])), out) < 0:
                            corners = corners[::-1]
                        n_idx = len(mesh.normals)
                        mesh.normals.append(out)
                        cap_flags = (wdb.WRAP_U | wdb.WRAP_V) if (tile and tile > 1.0 + 1e-6) else 0
                        face = wdb.Face(vertices=[], normals=[], surface=s, flags=cap_flags)
                        for idx_c, cp in enumerate(corners):
                            face.vertices.append(len(mesh.vertices))
                            face.normals.append(n_idx)
                            mesh.vertices.append(cp)
                            u = ((si + (1 if idx_c == 1 else (0.5 if idx_c == 2 else 0))) / float(sides)) * (tile or 1.0)
                            v = (1.0 if idx_c == 2 else ri / float(rings)) * (tile or 1.0)
                            mesh.uvs.append((u, v))
                            mesh.vertex_colours.append(0xFFFFFFFF)
                        mesh.faces.append(face)
                    else:
                        self.quad(mesh, [p00, p10, p11, p01], out, (0, 1, 0), s, tile)
            self.ceilings.append(at[1] + h)
            for si in range(sides):
                t0 = 2.0 * math.pi * (si / float(sides))
                self.grow(world((r * math.sin(t0), 0.0, r * math.cos(t0))))
        elif kind == "sphere":
            r = self.numbers(thing, "radius", 1)
            rings = max(3, min(16, int(thing.get("rings", 8))))
            sides = max(6, min(32, int(thing.get("sides", 16))))
            s = slot(thing.get("surface", "#88c8ff"), "surface")
            for ri in range(rings):
                phi0 = -0.5 * math.pi + math.pi * (ri / float(rings))
                phi1 = -0.5 * math.pi + math.pi * ((ri + 1) / float(rings))
                r0, y0 = r * math.cos(phi0), r * math.sin(phi0)
                r1, y1 = r * math.cos(phi1), r * math.sin(phi1)
                for si in range(sides):
                    t0 = 2.0 * math.pi * (si / float(sides))
                    t1 = 2.0 * math.pi * ((si + 1) / float(sides))
                    p00 = (r0 * math.sin(t0), y0, r0 * math.cos(t0))
                    p10 = (r0 * math.sin(t1), y0, r0 * math.cos(t1))
                    p11 = (r1 * math.sin(t1), y1, r1 * math.cos(t1))
                    p01 = (r1 * math.sin(t0), y1, r1 * math.cos(t0))
                    tm = 0.5 * (t0 + t1)
                    pm = 0.5 * (phi0 + phi1)
                    out = _norm((math.cos(pm) * math.sin(tm), math.sin(pm), math.cos(pm) * math.cos(tm)))
                    if ri == 0:
                        corners = [(0.0, -r, 0.0), p11, p01]
                    elif ri == rings - 1:
                        corners = [p00, p10, (0.0, r, 0.0)]
                    else:
                        self.quad(mesh, [p00, p10, p11, p01], out, (0, 1, 0), s, tile)
                        continue
                    if _dot(_cross(_sub(corners[1], corners[0]), _sub(corners[2], corners[0])), out) < 0:
                        corners = corners[::-1]
                    n_idx = len(mesh.normals)
                    mesh.normals.append(out)
                    face = wdb.Face(vertices=[], normals=[], surface=s)
                    for cp in corners:
                        face.vertices.append(len(mesh.vertices))
                        face.normals.append(n_idx)
                        mesh.vertices.append(cp)
                        mesh.uvs.append((0.5 + math.atan2(cp[0], cp[2]) / (2.0 * math.pi), 0.5 + cp[1] / max(2.0 * r, 1e-6)))
                        mesh.vertex_colours.append(0xFFFFFFFF)
                    mesh.faces.append(face)
            self.grow(world((-r, 0.0, -r)))
            self.grow(world((r, 0.0, r)))
        elif kind == "pyramid":
            r = self.numbers(thing, "radius", 1)
            h = self.numbers(thing, "height", 1)
            n = max(3, min(32, int(thing.get("sides", 4))))
            s = slot(thing.get("surface", "#c8a858"), "surface")
            ring = [(r * math.sin(2.0 * math.pi * i / n), r * math.cos(2.0 * math.pi * i / n)) for i in range(n)]
            apex = (0.0, h, 0.0)
            for i in range(n):
                a, b = ring[i], ring[(i + 1) % n]
                p0, p1 = (a[0], 0.0, a[1]), (b[0], 0.0, b[1])
                mid = (0.5 * (a[0] + b[0]), 0.5 * (a[1] + b[1]))
                out = _norm((mid[0] * h, r * r, mid[1] * h))
                corners = [p0, p1, apex]
                if _dot(_cross(_sub(corners[1], corners[0]), _sub(corners[2], corners[0])), out) < 0:
                    corners = corners[::-1]
                n_idx = len(mesh.normals)
                mesh.normals.append(out)
                face = wdb.Face(vertices=[], normals=[], surface=s)
                uvs_tri = [(0.0, 0.0), (1.0, 0.0), (0.5, 1.0)]
                for cp, uv in zip(corners, uvs_tri):
                    face.vertices.append(len(mesh.vertices))
                    face.normals.append(n_idx)
                    mesh.vertices.append(cp)
                    mesh.uvs.append(uv)
                    mesh.vertex_colours.append(0xFFFFFFFF)
                mesh.faces.append(face)
            self.polygon(mesh, [(p[0], 0.0, p[1]) for p in ring], (0, -1, 0), s)
            if solid:
                pts = [world((p[0], 0.0, p[1])) for p in ring]
                for i in range(n):
                    self.wall(pts[i], pts[(i + 1) % n])
            for p in ring:
                self.grow(world((p[0], 0.0, p[1])))
        elif kind == "ring":
            R = float(thing.get("major_radius", thing.get("radius", 1.5)))
            r = float(thing.get("minor_radius", 0.12))
            segs = max(6, min(36, int(thing.get("segments", 20))))
            tsegs = max(4, min(16, int(thing.get("tube_segments", 8))))
            tilt_rad = math.radians(float(thing.get("tilt", 0.0)))
            ct, st = math.cos(tilt_rad), math.sin(tilt_rad)
            s = slot(thing.get("surface", "#d8b458"), "surface")

            def torus_pt(u_a, v_a):
                cx = (R + r * math.cos(v_a)) * math.cos(u_a)
                cy = r * math.sin(v_a)
                cz = (R + r * math.cos(v_a)) * math.sin(u_a)
                return (cx, cy * ct - cz * st, cy * st + cz * ct)

            for i in range(segs):
                u0 = 2.0 * math.pi * (i / float(segs))
                u1 = 2.0 * math.pi * ((i + 1) / float(segs))
                for j in range(tsegs):
                    v0 = 2.0 * math.pi * (j / float(tsegs))
                    v1 = 2.0 * math.pi * ((j + 1) / float(tsegs))
                    p00 = torus_pt(u0, v0)
                    p10 = torus_pt(u1, v0)
                    p11 = torus_pt(u1, v1)
                    p01 = torus_pt(u0, v1)
                    um, vm = 0.5 * (u0 + u1), 0.5 * (v0 + v1)
                    nx = math.cos(vm) * math.cos(um)
                    ny = math.sin(vm)
                    nz = math.cos(vm) * math.sin(um)
                    out = _norm((nx, ny * ct - nz * st, ny * st + nz * ct))
                    tx, tz = -math.sin(um), math.cos(um)
                    ring_up = _norm((tx, -tz * st, tz * ct))
                    self.quad(mesh, [p00, p10, p11, p01], out, ring_up, s, tile)
            self.grow(world((-R - r, 0.0, -R - r)))
            self.grow(world((R + r, 0.0, R + r)))
        elif kind == "arch":
            w = float(thing.get("width", 3.0))
            h = float(thing.get("height", 3.6))
            d = float(thing.get("depth", 0.6))
            thick = float(thing.get("thickness", 0.45))
            segs = max(4, min(16, int(thing.get("segments", 8))))
            rows = _turn(float(thing.get("facing", thing.get("turn", 0.0))))
            world = lambda p: _to_world(rows, at, p)          # noqa: E731
            s = slot(thing.get("surface", "#667090"), "surface")
            r_in = max(0.3, w * 0.5 - thick)
            r_out = w * 0.5
            spring_y = max(0.5, h - r_out)
            hd = d * 0.5

            def add_pillar(x0, x1):
                for a, b, out in (((x0, -hd), (x1, -hd), (0, 0, -1)), ((x1, -hd), (x1, hd), (1, 0, 0)),
                                  ((x1, hd), (x0, hd), (0, 0, 1)), ((x0, hd), (x0, -hd), (-1, 0, 0))):
                    self.quad(mesh, [(a[0], 0, a[1]), (b[0], 0, b[1]), (b[0], spring_y, b[1]), (a[0], spring_y, a[1])],
                              out, (0, 1, 0), s, tile)
                if solid:
                    cs = [world((x0, 0, -hd)), world((x1, 0, -hd)), world((x1, 0, hd)), world((x0, 0, hd))]
                    for ci in range(4):
                        self.wall(cs[ci], cs[(ci + 1) % 4])

            add_pillar(-r_out, -r_in)
            add_pillar(r_in, r_out)
            for i in range(segs):
                a0 = math.pi * (1.0 - i / float(segs))
                a1 = math.pi * (1.0 - (i + 1) / float(segs))
                ix0, iy0 = r_in * math.cos(a0), spring_y + r_in * math.sin(a0)
                ix1, iy1 = r_in * math.cos(a1), spring_y + r_in * math.sin(a1)
                ox0, oy0 = r_out * math.cos(a0), spring_y + r_out * math.sin(a0)
                ox1, oy1 = r_out * math.cos(a1), spring_y + r_out * math.sin(a1)
                am = 0.5 * (a0 + a1)
                self.quad(mesh, [(ix0, iy0, hd), (ox0, oy0, hd), (ox1, oy1, hd), (ix1, iy1, hd)], (0, 0, 1), (0, 1, 0), s, tile)
                self.quad(mesh, [(ix0, iy0, -hd), (ox0, oy0, -hd), (ox1, oy1, -hd), (ix1, iy1, -hd)], (0, 0, -1), (0, 1, 0), s, tile)
                self.quad(mesh, [(ox0, oy0, -hd), (ox1, oy1, -hd), (ox1, oy1, hd), (ox0, oy0, hd)],
                          (math.cos(am), math.sin(am), 0.0), (0, 0, 1), s, tile)
                self.quad(mesh, [(ix0, iy0, -hd), (ix1, iy1, -hd), (ix1, iy1, hd), (ix0, iy0, hd)],
                          (-math.cos(am), -math.sin(am), 0.0), (0, 0, 1), s, tile)
            self.grow(world((-r_out, 0.0, -hd)))
            self.grow(world((r_out, 0.0, hd)))
        elif kind == "light":
            ltype_map = {
                "point": wdb.LIGHT_POINT,
                "directional": wdb.LIGHT_DIRECTIONAL,
                "spot": wdb.LIGHT_SPOT,
                "parallel_point": wdb.LIGHT_PARALLEL_POINT,
            }
            lkind = str(thing.get("light_type", "point")).lower()
            if lkind not in ltype_map:
                raise FormatError(f"{name}: light_type must be point, directional, spot or parallel_point")
            col = colour_of(thing.get("color", thing.get("colour", "#fff4d8")))
            if col is None:
                raise FormatError(f"{name}: light color should be like #fff4d8")
            ldir = thing.get("direction")
            if ldir is not None and len(ldir) == 3:
                rows = look_rows(tuple(float(v) for v in ldir))
            frame = wdb.Frame(name=name, transform=_place(rows, at))
            frame.lights.append(wdb.Light(
                type=ltype_map[lkind],
                colour=0xFF000000 | (col[0] << 16) | (col[1] << 8) | col[2],
                constant=float(thing.get("constant", 1.0)),
                linear=float(thing.get("linear", 0.02)),
                quadratic=float(thing.get("quadratic", 0.0)),
                penumbra=float(thing.get("penumbra", 0.5)),
                umbra=float(thing.get("umbra", 0.4)),
            ))
            return frame
        else:
            raise FormatError(f"{name}: unknown kind {kind!r}; use room, box, floor, panel, column, dome, sphere, pyramid, ring, arch, light or portal")
        mesh.surfaces = surfaces
        frame = wdb.Frame(name=name, transform=_place(rows, at), meshes=[mesh] if mesh.faces else [])
        spin = thing.get("spin")
        if spin:
            angle = math.radians(float(spin)) % (2 * math.pi)
            frame.rotation_axis, frame.rotation_angle = (0.0, 1.0, 0.0), angle
        if link:
            url = str(link.get("url", ""))
            if not url:
                raise FormatError(f"{name}: a link needs a url")
            self.links.append(hotlinks.Hotlink(name, hotlinks.WEB_LINK, address=url,
                                               description=str(link.get("description", ""))))
        if portal:
            for key in ("server", "channel"):
                if not portal.get(key):
                    raise FormatError(f"{name}: a portal needs a {key}")
            channel = str(portal["channel"])
            channel = channel if channel.startswith(("#", "%")) else "#" + channel
            self.links.append(hotlinks.Hotlink(name, hotlinks.PORTAL, server=str(portal["server"]), channel=channel,
                                               description=str(portal.get("description", "")),
                                               walk_in=bool(portal.get("walk_in", True)),
                                               enabled=bool(portal.get("enabled", True)),
                                               editable=bool(portal.get("editable", False)),
                                               reach=float(portal.get("reach", 10000.0))))
        return frame

    # ---- the world ---------------------------------------------------------------------------------

    def camera(self, name, rows, position):
        return wdb.Frame(name=name, transform=_place(rows, position))

    def build(self):
        spec = self.spec
        root = wdb.Frame()
        things = spec.get("things") or []
        if not isinstance(things, list):
            raise FormatError('"things" is a list of things')
        for i, thing in enumerate(things):
            root.children.append(self.thing(thing, i))
        # V-Chat's cameras sit at eye height, and its height limits bound the eye, not the feet: in the
        # shipped worlds the entry point is 1.5 to 2.5 above the floor and the bottom limit about 1.5.
        limits = spec.get("limits") or {}
        ground = min(self.floor_heights) if self.floor_heights else 0.0
        bottom = float(limits.get("bottom", ground + EYE - 0.1))
        top = float(limits.get("top", max(self.ceilings) - 0.3 if self.ceilings else ground + 10.0))
        entry = spec.get("entry") or {}
        at = entry.get("at", [0.0, 0.0])
        at = [float(at[0]), ground + EYE, float(at[1])] if len(at) == 2 else [float(v) for v in at]
        b = math.radians(float(entry.get("facing", 0.0)))
        root.children.insert(0, self.camera("avatar", look_rows((math.sin(b), 0.0, math.cos(b))), at))
        overview = spec.get("overview", "auto")
        if overview:
            e = self.extent if self.extent[0] != math.inf else [-10, 10, -10, 10]
            centre = [(e[0] + e[1]) / 2, bottom, (e[2] + e[3]) / 2]
            span = max(e[1] - e[0], e[3] - e[2], 4.0)
            if overview == "auto":
                spot, target = [centre[0], bottom + 1.1 * span, centre[2] - 0.6 * span], centre
            else:
                spot = [float(v) for v in overview["at"]]
                target = [float(v) for v in overview.get("look_at", centre)]
            root.children.insert(1, self.camera("camera1", look_rows(_sub(target, spot)), spot))
        if spec.get("ambient", "#808080") is not None:
            c = colour_of(spec.get("ambient", "#808080"))
            if c is None:
                raise FormatError("ambient should be a colour like #808080, or null")
            root.lights.append(wdb.Light(type=wdb.LIGHT_AMBIENT, colour=0xFF000000 | (c[0] << 16) | (c[1] << 8) | c[2],
                                         constant=1.0, penumbra=0.5, umbra=0.4))
        for w in spec.get("walls") or []:
            if len(w) != 4:
                raise FormatError("each extra wall is [x1, z1, x2, z2]")
            self.walls.append(wdb.Wall(*(float(v) for v in w)))
        background = colour_of(spec.get("background", "#000000"))
        if background is None:
            raise FormatError("background should be a colour like #101018")
        world = wdb.World(background=0xFF000000 | (background[0] << 16) | (background[1] << 8) | background[2],
                          walls=self.walls, top=top, bottom=bottom, root=root)
        problems = world.problems()
        if problems:
            raise FormatError("; ".join(problems))
        return world

    def write(self, folder):
        world = self.build()
        data = os.path.join(folder, "Data")
        os.makedirs(data, exist_ok=True)
        world.save(os.path.join(data, "world.wdb"))
        if self.links:
            hotlinks.save(self.links, os.path.join(data, "hotlinks.txt"))
        about = self.spec.get("about")
        if about:
            with open(os.path.join(data, "about.txt"), "wb") as f:
                f.write(letters.write("\r\n".join(str(about).rstrip().splitlines()) + "\r\n"))
        limit = int(self.spec.get("texture_size", 256))
        counts = {}
        written = []
        used = [t for t in self.textures.values() if t["file"]]
        if used:
            os.makedirs(os.path.join(folder, "Images"), exist_ok=True)
        for t in used:
            pic = image.load(t["path"], key_green=True)
            pic = fit_texture(pic, t["frames"], limit, self.notes, t["file"])
            quantize.count_colours(pic, counts)
            gif.save(quantize.to_indexed(pic), os.path.join(folder, "Images", t["file"]))
            written.append(t["file"])
        unused = [name for name, t in self.textures.items() if not t["file"]]
        if unused:
            self.notes.append("textures not used by anything: " + ", ".join(unused))
        colours = quantize.world_palette(counts, quantize.plain_colours(world))
        vpalette.Palette(colours).save(os.path.join(data, "world.pal"))
        written_sounds = self._write_sounds(folder)
        return {"folder": os.path.abspath(folder), "things": len(world.root.children), "walls": len(self.walls),
                "hotlinks": len(self.links), "textures": written, "sounds": written_sounds,
                "faces": sum(len(m.faces) for f, _ in world.walk() for m in f.meshes),
                "height_limits": {"bottom": world.bottom, "top": world.top}, "notes": self.notes}

    def _write_sounds(self, folder):
        sounds_spec = self.spec.get("sounds")
        if not sounds_spec or not isinstance(sounds_spec, dict):
            return []
        event_map = {"enter": "ENTER", "background": "BACKGND", "backgnd": "BACKGND",
                     "collide": "COLLIDE", "exit": "EXIT"}
        snd_dir = os.path.join(folder, "Sounds")
        os.makedirs(snd_dir, exist_ok=True)
        written = []
        lines = ["<HTML><HEAD><TITLE>Sounds</TITLE></HEAD><BODY>"]
        for key, src in sounds_spec.items():
            ev = event_map.get(str(key).lower())
            if not ev or not src:
                continue
            src_str = str(src)
            if src_str.lower().startswith("preset:"):
                preset = src_str.split(":", 1)[1].strip()
                fname = f"{preset}.wav"
                dur = 4.0 if ev == "BACKGND" else (0.35 if ev == "COLLIDE" else 1.2)
                wav_bytes = procedural.generate_wav(preset, duration_s=dur)
                with open(os.path.join(snd_dir, fname), "wb") as f:
                    f.write(wav_bytes)
            else:
                path = src_str if os.path.isabs(src_str) else os.path.join(self.base_dir, src_str)
                if not os.path.isfile(path):
                    raise FormatError(f"sound {key}: no file at {path}")
                fname = os.path.basename(path)
                shutil.copy2(path, os.path.join(snd_dir, fname))
            written.append(fname)
            loop_attr = ' LOOP="TRUE"' if ev == "BACKGND" else ' LOOP="FALSE"'
            lines.append(f'<EMBED SRC="{fname}" EVENT="{ev}"{loop_attr}>')
        lines.append("</BODY></HTML>")
        if written:
            with open(os.path.join(snd_dir, "sound.htm"), "wb") as f:
                f.write(b"".join(letters.write(line) + b"\r\n" for line in lines))
        return written


def _power_of_two(n, limit):
    p = 1
    while p * 2 <= min(n, limit):
        p *= 2
    if p < min(n, limit) and p * 2 <= limit and (n - p) > (p * 2 - n):
        p *= 2
    return max(p, 1)


def fit_texture(pic, frames, limit, notes=None, name="texture"):
    """A picture with power-of-two sides (each animation frame's height too), no larger than limit."""
    frames = max(1, frames)
    frame_h = max(1, pic.height // frames)
    w2, h2 = _power_of_two(pic.width, limit), _power_of_two(frame_h, limit)
    w2, h2 = max(w2, 16) if pic.width >= 16 else w2, max(h2, 16) if frame_h >= 16 else h2
    if (w2, h2) == (pic.width, frame_h) and frame_h * frames == pic.height:
        return pic
    out = image.Image.blank(w2, h2 * frames)
    for i in range(frames):
        band = pic.crop(0, i * pic.height // frames, pic.width, (i + 1) * pic.height // frames - i * pic.height // frames)
        out.paste(band.resized(w2, h2), 0, i * h2)
    if notes is not None:
        what = f"{frames} frames of {w2} x {h2}" if frames > 1 else f"{w2} x {h2}"
        notes.append(f"{name}: resized from {pic.width} x {pic.height} to {what}")
    return out


def build_world(spec, folder, base_dir="."):
    """Writes the world described by spec into folder. Returns a report."""
    return Builder(spec, base_dir).write(folder)
