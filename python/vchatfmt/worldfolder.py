"""A whole V-Chat world folder: what is in it, where things are, and what V-Chat would make of it.

Written for people and agents alike: describe() gives plain data, narrate() a
short account in words, check() the problems V-Chat would have.

    w = worldfolder.open_world("C:/Program Files/V-Chat/Worlds/Lobby")
    print(w.narrate())
    for problem in w.check():
        print(problem)

Places use V-Chat's own axes: x runs east, z north and y up. Directions are
compass bearings: 0 is north (+z), 90 east (+x).
"""
import math
import os
import re

from . import hotlinks, letters, palette as vpalette, png8, wdb
from ._binary import FormatError

ANIM = re.compile(r"^anim(\d\d)(\d\d)", re.IGNORECASE)
PORTAL = re.compile(r"^portal\d", re.IGNORECASE)
POINTS = ("north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west")
TEXTURE_EXTENSIONS = (".gif", ".png", ".bmp", ".jpg")


def bearing(dx, dz):
    """Compass bearing of a direction on the ground, 0 to 360, 0 being north (+z)."""
    return math.degrees(math.atan2(dx, dz)) % 360.0


def compass(degrees):
    return POINTS[int((degrees % 360.0) / 45.0 + 0.5) % 8]


def _mul(a, b):
    """Row-vector 4 x 4 product: a then b."""
    return [sum(a[r * 4 + k] * b[k * 4 + c] for k in range(4)) for r in range(4) for c in range(4)]


def _apply(m, v):
    x, y, z = v
    return (x * m[0] + y * m[4] + z * m[8] + m[12],
            x * m[1] + y * m[5] + z * m[9] + m[13],
            x * m[2] + y * m[6] + z * m[10] + m[14])


def _round(v, places=2):
    return [round(float(c), places) + 0.0 for c in v]


def resolve(path):
    """(world folder, data folder, world.wdb) for a world folder, its Data folder or its world.wdb."""
    path = os.path.abspath(path)
    if os.path.isfile(path):
        data = os.path.dirname(path)
        wdb_path = path
    elif os.path.isfile(os.path.join(path, "Data", "world.wdb")):
        data = os.path.join(path, "Data")
        wdb_path = os.path.join(data, "world.wdb")
    elif os.path.isfile(os.path.join(path, "world.wdb")):
        data, wdb_path = path, os.path.join(path, "world.wdb")
    else:
        found = [os.path.join(path, d) for d in os.listdir(path) if d.lower() == "data"] if os.path.isdir(path) else []
        for d in found:
            for f in os.listdir(d):
                if f.lower() == "world.wdb":
                    return path, d, os.path.join(d, f)
        raise FormatError(f"no world.wdb in {path}")
    folder = os.path.dirname(data) if os.path.basename(data).lower() == "data" else data
    return folder, data, wdb_path


def find_worlds(root, limit=500):
    """World folders under root (a V-Chat install, its Worlds folder, or any folder)."""
    found = []
    for base, dirs, files in os.walk(root):
        dirs.sort()
        if any(f.lower() == "world.wdb" for f in files):
            folder = os.path.dirname(base) if os.path.basename(base).lower() == "data" else base
            found.append(folder)
            if len(found) >= limit:
                break
    return found


def _child(folder, name):
    """A folder's entry by name, ignoring case, as Windows would find it."""
    if not os.path.isdir(folder):
        return None
    for entry in os.listdir(folder):
        if entry.lower() == name.lower():
            return os.path.join(folder, entry)
    return None


class World:
    def __init__(self, path):
        self.folder, self.data_dir, self.wdb_path = resolve(path)
        self.name = os.path.basename(self.folder.rstrip("\\/"))
        self.world = wdb.load(self.wdb_path)
        self.images_dirs = [d for d in (_child(self.folder, "Images"),
                                        _child(os.path.join(os.path.dirname(os.path.dirname(self.folder)), "Shared"),
                                               "Images"), self.data_dir) if d]
        self.links, self.links_error = [], None
        path = _child(self.data_dir, "hotlinks.txt")
        if path:
            try:
                self.links = hotlinks.load(path)
            except FormatError as error:
                self.links_error = str(error)
        path = _child(self.data_dir, "about.txt")
        self.about = None
        if path:
            with open(path, "rb") as f:
                self.about = letters.read(f.read()).replace("\r\n", "\n").strip()
        self._frames = None

    # ---- frames in world space ---------------------------------------------------------------------

    def frames(self):
        """(frame, world matrix, parent's name path) for every frame, depth first, root excluded."""
        if self._frames is None:
            out = []

            def walk(frame, parent, path):
                m = _mul(list(frame.transform), parent)
                out.append((frame, m, path))
                for child in frame.children:
                    walk(child, m, path + [frame.name] if frame.name else path)

            root = self.world.root
            for child in root.children:
                walk(child, list(root.transform), [])
            self._frames = out
        return self._frames

    def frame_bounds(self, frame, m):
        """(min corner, max corner) of a frame's own meshes in world space, or None."""
        lo, hi = [math.inf] * 3, [-math.inf] * 3
        for mesh in frame.meshes:
            for v in mesh.vertices:
                p = _apply(m, v)
                for k in range(3):
                    lo[k] = min(lo[k], p[k])
                    hi[k] = max(hi[k], p[k])
        return (lo, hi) if lo[0] != math.inf else None

    def bounds(self):
        lo, hi = [math.inf] * 3, [-math.inf] * 3
        for frame, m, _ in self.frames():
            b = self.frame_bounds(frame, m)
            if b:
                for k in range(3):
                    lo[k] = min(lo[k], b[0][k])
                    hi[k] = max(hi[k], b[1][k])
        for w in self.world.walls:
            for x, z in ((w.x1, w.z1), (w.x2, w.z2)):
                lo[0], hi[0] = min(lo[0], x), max(hi[0], x)
                lo[2], hi[2] = min(lo[2], z), max(hi[2], z)
        if lo[0] == math.inf:
            return [0.0, 0.0, 0.0], [0.0, 0.0, 0.0]
        return lo, hi

    def place(self, name):
        """Where a named frame is: its world matrix and the centre of its geometry (or its origin)."""
        for frame, m, _ in self.frames():
            if frame.name.lower() == name.lower():
                b = self.frame_bounds(frame, m)
                centre = [(b[0][k] + b[1][k]) / 2 for k in range(3)] if b else [m[12], m[13], m[14]]
                return m, centre, b
        return None

    def viewpoint(self, name):
        """A camera frame's position and the bearing it faces (its +z axis), or None."""
        found = self.place(name)
        if not found:
            return None
        m = found[0]
        dx, dy, dz = m[8], m[9], m[10]
        length = math.sqrt(dx * dx + dy * dy + dz * dz) or 1.0
        return {"position": _round(m[12:15]), "bearing": round(bearing(dx, dz), 1),
                "facing": compass(bearing(dx, dz)), "pitch": round(math.degrees(math.asin(max(-1, min(1, dy / length)))), 1)}

    # ---- textures ----------------------------------------------------------------------------------

    def texture_path(self, name):
        want = name.lower()
        base = os.path.splitext(want)[0]
        for exact in (True, False):
            for folder in self.images_dirs:
                for entry in os.listdir(folder):
                    low = entry.lower()
                    if (exact and low == want) or (not exact and os.path.splitext(low)[0] == base
                                                   and os.path.splitext(low)[1] in TEXTURE_EXTENSIONS):
                        return os.path.join(folder, entry)
        return None

    # ---- what is in it -----------------------------------------------------------------------------

    def describe(self, max_objects=150):
        """The world as plain data, for people and agents."""
        lo, hi = self.bounds()
        links = {l.object.lower(): l for l in self.links}
        objects, portals, web, spinning, animated = [], [], [], [], []
        named_frames = 0
        for frame, m, path in self.frames():
            if not frame.name:
                continue
            named_frames += 1
            low = frame.name.lower()
            if low in ("avatar", "camera1") or low.startswith("_cd"):
                continue
            b = self.frame_bounds(frame, m)
            centre = [(b[0][k] + b[1][k]) / 2 for k in range(3)] if b else [m[12], m[13], m[14]]
            size = [b[1][k] - b[0][k] for k in range(3)] if b else [0.0, 0.0, 0.0]
            entry = {"name": frame.name, "at": _round(centre), "size": _round(size)}
            if path:
                entry["inside"] = path[-1]
            textures = sorted({os.path.splitext(s.texture)[0].lower() for mesh in frame.meshes
                               for s in mesh.surfaces if s.texture})
            if textures:
                entry["textures"] = textures[:6]
            if frame.rotation_angle:
                turn = math.degrees(frame.rotation_angle)
                turn = turn - 360 if turn > 180 else turn
                entry["spins"] = round(turn, 2)
                spinning.append(frame.name)
            anim = ANIM.match(frame.name)
            if anim and frame.meshes:
                entry["animated"] = {"frames": int(anim.group(1)), "seconds_each": int(anim.group(2)) / 100}
                animated.append(frame.name)
            link = links.get(low)
            if link:
                if link.kind == hotlinks.PORTAL:
                    portal = {"object": frame.name, "at": _round(centre), "server": link.server,
                              "channel": link.channel, "description": link.description,
                              "walk_in": bool(link.walk_in and PORTAL.match(frame.name)),
                              "enabled": link.enabled, "reach": link.reach}
                    if link.destination:
                        portal["arrive_at"] = _round(link.destination[:3])
                    portals.append(portal)
                    entry["portal"] = link.channel
                else:
                    web.append({"object": frame.name, "at": _round(centre), "address": link.address,
                                "description": link.description})
                    entry["link"] = link.address
            if frame.meshes or link:
                objects.append(entry)
        objects.sort(key=lambda o: (not ("portal" in o or "link" in o), -(o["size"][0] * o["size"][2] + o["size"][1])))
        world = self.world
        out = {
            "name": self.name,
            "folder": self.folder,
            "about": self.about,
            "extent": {"west": round(lo[0], 2), "east": round(hi[0], 2), "south": round(lo[2], 2),
                       "north": round(hi[2], 2), "low": round(lo[1], 2), "high": round(hi[1], 2)},
            "background": "#%06x" % (world.background & 0xFFFFFF),
            "height_limits": {"bottom": round(world.bottom, 3), "top": round(world.top, 3)},
            "entry": self.viewpoint("avatar"),
            "overview": self.viewpoint("camera1"),
            "walls": len(world.walls),
            "portals": portals,
            "web_links": web,
            "unlinked_hotlinks": [l.object for l in self.links if not self.place(l.object)],
            "spinning": spinning,
            "animated": animated,
            "lights": [{"in": frame.name or "(unnamed)", "type": _LIGHTS.get(l.type, str(l.type)),
                        "colour": "#%06x" % (l.colour & 0xFFFFFF)}
                       for frame, _, _ in self.frames() for l in frame.lights][:40]
                      + [{"in": "(whole world)", "type": "ambient", "colour": "#%06x" % (l.colour & 0xFFFFFF)}
                         for l in world.root.lights if l.type == wdb.LIGHT_AMBIENT],
            "counts": {"frames": len(self.frames()), "named_frames": named_frames, "objects": len(objects),
                       "faces": sum(len(mesh.faces) for f, _, _ in self.frames() for mesh in f.meshes),
                       "textures": len(world.textures())},
            "objects": objects[:max_objects],
        }
        if self.links_error:
            out["hotlinks_error"] = self.links_error
        return out

    def narrate(self, d=None):
        """A short account of the world in words, for someone about to walk into it."""
        d = d or self.describe()
        e = d["extent"]
        lines = [f"{d['name']}: about {e['east'] - e['west']:.0f} units east to west and "
                 f"{e['north'] - e['south']:.0f} north to south, {e['high'] - e['low']:.0f} high."]
        if d["about"]:
            lines.append("About: " + " ".join(d["about"].split())[:400])
        entry = d["entry"]
        if entry:
            p = entry["position"]
            lines.append(f"You arrive at x {p[0]}, z {p[2]} (height {p[1]}), facing {entry['facing']} "
                         f"({entry['bearing']:.0f}°).")
        else:
            lines.append("The world has no entry point; V-Chat chooses where you arrive.")
        h = d["height_limits"]
        lines.append(f"Avatars stay between heights {h['bottom']:g} and {h['top']:g}; {d['walls']} walls block the way.")
        for p in d["portals"]:
            how = "walk into it or click it" if p["walk_in"] else "click it"
            where = f"at x {p['at'][0]}, z {p['at'][2]}"
            lines.append(f"Portal {p['object']} {where} leads to {p['channel']} on {p['server']} ({how})"
                         + (f": {p['description']}" if p["description"] else "") + ".")
        for w in d["web_links"][:20]:
            lines.append(f"{w['object']} at x {w['at'][0]}, z {w['at'][2]} links to {w['address']}"
                         + (f" ({w['description']})" if w["description"] else "") + ".")
        if len(d["web_links"]) > 20:
            lines.append(f"…and {len(d['web_links']) - 20} more web links.")
        if d["spinning"]:
            lines.append("Spinning: " + ", ".join(d["spinning"][:12]) + ".")
        if d["animated"]:
            lines.append("Animated: " + ", ".join(d["animated"][:12]) + ".")
        big = [o for o in d["objects"] if "portal" not in o and "link" not in o][:12]
        if big:
            lines.append("Largest things: " + "; ".join(
                f"{o['name']} at x {o['at'][0]}, z {o['at'][2]} ({o['size'][0]:.0f} by {o['size'][2]:.0f}, "
                f"{o['size'][1]:.0f} high)" for o in big) + ".")
        return "\n".join(lines)

    # ---- what V-Chat would make of it ---------------------------------------------------------------

    def check(self):
        """Problems V-Chat would have with this world, worst first. Empty when all is well."""
        found = list(self.world.problems())
        world = self.world
        if self.links_error:
            found.append(f"hotlinks.txt: {self.links_error}")
        names = {frame.name.lower() for frame, _, _ in self.frames()}
        for link in self.links:
            if link.object.lower() not in names:
                found.append(f"hotlinks.txt names {link.object}, which the world does not have")
            if link.kind == hotlinks.PORTAL and link.walk_in and not PORTAL.match(link.object):
                found.append(f"{link.object}: walking in only works for objects named portal and a digit")
        pal = _child(self.data_dir, "world.pal")
        if not pal:
            found.append("Data has no world.pal")
        else:
            with open(pal, "rb") as f:
                problem = vpalette.client_problem(f.read())
            if problem:
                found.append(f"world.pal: {problem}")
        if "avatar" not in names:
            found.append("no entry point (a frame named avatar): V-Chat chooses where avatars arrive")
        if "camera1" not in names:
            found.append("no overview camera (a frame named camera1)")
        if world.top <= world.bottom:
            found.append(f"the top height limit ({world.top:g}) is not above the bottom one ({world.bottom:g})")
        frames_for = {}
        for frame, _, _ in self.frames():
            anim = ANIM.match(frame.name)
            for mesh in frame.meshes:
                for s in mesh.surfaces:
                    if s.texture:
                        frames_for.setdefault(s.texture.lower(), int(anim.group(1)) if anim else 1)
        for name in world.textures():
            path = self.texture_path(name)
            if not path:
                found.append(f"texture {name} is missing")
                continue
            size = _image_size(path)
            if size is None:
                found.append(f"texture {name} cannot be read")
                continue
            w, h = size
            frames = max(1, frames_for.get(name.lower(), 1))
            fh = h // frames
            if not (_power_of_two(w) and 16 <= w <= 512 and _power_of_two(fh) and 16 <= fh <= 512 and fh * frames == h):
                what = f"{frames} frames of {w} x {fh}" if frames > 1 else f"{w} x {h}"
                found.append(f"texture {name} is {what}; V-Chat resamples it (sides should be powers of two, 16 to 512)")
        return found


_LIGHTS = {wdb.LIGHT_AMBIENT: "ambient", wdb.LIGHT_POINT: "point", wdb.LIGHT_SPOT: "spot",
           wdb.LIGHT_DIRECTIONAL: "directional", wdb.LIGHT_PARALLEL_POINT: "parallel point"}


def _power_of_two(n):
    return n > 0 and n & (n - 1) == 0


def _image_size(path):
    with open(path, "rb") as f:
        head = f.read(32)
    if head[:6] in (b"GIF87a", b"GIF89a"):
        return int.from_bytes(head[6:8], "little"), int.from_bytes(head[8:10], "little")
    if head[:8] == png8.SIGNATURE:
        return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")
    if head[:2] == b"BM":
        return int.from_bytes(head[18:22], "little"), abs(int.from_bytes(head[22:26], "little", signed=True))
    return None


def open_world(path):
    return World(path)
