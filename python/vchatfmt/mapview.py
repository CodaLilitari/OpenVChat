"""A top-down map of a V-Chat world, drawn in pure Python.

North (+z) is up and east (+x) is to the right. Geometry above the world's top
height limit is left out, so ceilings don't hide the rooms. Collision walls are
red, the entry point is a yellow arrow, portals are magenta and web links cyan;
portals and links carry numbers that key() lists.

    w = worldfolder.open_world("Worlds/Lobby")
    picture, key = mapview.draw(w, size=768)
    image.save_png(picture, "lobby-map.png")
"""
import math
import os

from . import image, worldfolder

DIGITS = {  # 3 x 5 pixel digits, one row per string
    "0": ("111", "101", "101", "101", "111"), "1": ("010", "110", "010", "010", "111"),
    "2": ("111", "001", "111", "100", "111"), "3": ("111", "001", "111", "001", "111"),
    "4": ("101", "101", "111", "001", "001"), "5": ("111", "100", "111", "001", "111"),
    "6": ("111", "100", "111", "101", "111"), "7": ("111", "001", "010", "010", "010"),
    "8": ("111", "101", "111", "101", "111"), "9": ("111", "101", "111", "001", "111"),
}
WALL = (230, 40, 40)
ENTRY = (255, 220, 0)
PORTAL = (255, 60, 220)
LINK = (40, 220, 255)
ME = (255, 255, 255)
PEOPLE = ((80, 255, 120), (255, 160, 60), (170, 130, 255), (255, 120, 170),
          (140, 230, 255), (220, 255, 90), (255, 210, 120), (150, 255, 210))
BACKGROUND = (24, 24, 30)
GRID = (44, 44, 54)


class Canvas:
    def __init__(self, width, height, colour):
        self.width, self.height = width, height
        self.buf = bytearray(bytes(colour)) * (width * height)

    def span(self, y, x0, x1, colour):
        if 0 <= y < self.height:
            x0, x1 = max(0, x0), min(self.width, x1)
            if x1 > x0:
                self.buf[3 * (y * self.width + x0):3 * (y * self.width + x1)] = bytes(colour) * (x1 - x0)

    def dot(self, x, y, colour, r=0):
        for yy in range(y - r, y + r + 1):
            self.span(yy, x - r, x + r + 1, colour)

    def line(self, x0, y0, x1, y1, colour, width=1):
        steps = int(max(abs(x1 - x0), abs(y1 - y0))) + 1
        r = width // 2
        for i in range(steps + 1):
            t = i / steps
            self.dot(int(round(x0 + (x1 - x0) * t)), int(round(y0 + (y1 - y0) * t)), colour, r)

    def polygon(self, pts, colour):
        ys = [p[1] for p in pts]
        n = len(pts)
        for y in range(max(0, int(min(ys))), min(self.height - 1, int(max(ys))) + 1):
            yc = y + 0.5
            xs = []
            for i in range(n):
                xa, ya = pts[i]
                xb, yb = pts[(i + 1) % n]
                if (ya <= yc < yb) or (yb <= yc < ya):
                    xs.append(xa + (yc - ya) * (xb - xa) / (yb - ya))
            xs.sort()
            for k in range(0, len(xs) - 1, 2):
                self.span(y, int(xs[k] + 0.5), int(xs[k + 1] + 0.5), colour)

    def number(self, x, y, n, colour, scale=2):
        text = str(n)
        w = (4 * len(text) - 1) * scale
        self.dot_rect(x - w // 2 - 2, y - 3 * scale - 2, w + 4, 5 * scale + 4, (0, 0, 0))
        for i, ch in enumerate(text):
            for row, bits in enumerate(DIGITS[ch]):
                for col, bit in enumerate(bits):
                    if bit == "1":
                        px = x - w // 2 + (4 * i + col) * scale
                        py = y - 3 * scale + row * scale
                        for dy in range(scale):
                            self.span(py + dy, px, px + scale, colour)

    def dot_rect(self, x, y, w, h, colour):
        for yy in range(y, y + h):
            self.span(yy, x, x + w, colour)

    def to_image(self):
        rgba = bytearray(4 * self.width * self.height)
        rgba[0::4] = self.buf[0::3]
        rgba[1::4] = self.buf[1::3]
        rgba[2::4] = self.buf[2::3]
        rgba[3::4] = b"\xff" * (self.width * self.height)
        return image.Image(self.width, self.height, rgba)


def _texture_colours(world):
    cache = {}

    def colour(name):
        key = name.lower()
        if key not in cache:
            cache[key] = None
            path = world.texture_path(name)
            if path and os.path.splitext(path)[1].lower() in (".gif", ".png"):
                try:
                    cache[key] = image.load(path, key_green=True).average_colour()
                except Exception:
                    pass
        return cache[key]
    return colour


def _area_of_interest(world, d):
    """The part of the world worth mapping: inside its walls if it has them, else all of it."""
    xs, zs = [], []
    for w in world.world.walls:
        xs += [w.x1, w.x2]
        zs += [w.z1, w.z2]
    for p in d["portals"] + d["web_links"]:
        xs.append(p["at"][0])
        zs.append(p["at"][2])
    for v in (d["entry"], d["overview"]):
        if v:
            xs.append(v["position"][0])
            zs.append(v["position"][2])
    if len(xs) < 2 or max(xs) - min(xs) < 1e-6 or max(zs) - min(zs) < 1e-6:
        e = d["extent"]
        xs, zs = [e["west"], e["east"]], [e["south"], e["north"]]
    pad = 0.08 * max(max(xs) - min(xs), max(zs) - min(zs), 1.0)
    return min(xs) - pad, max(xs) + pad, min(zs) - pad, max(zs) + pad


def draw(world, size=768, cut=None, people=()):
    """(picture, key): the map as an image.Image, and what its numbers mean.

    people, when given, are avatars to mark on top: dicts with "at" ([x, y, z]),
    an optional compass "bearing", an optional "nick", and "me" true for the
    viewer (drawn white, with a facing tick). The others are coloured and
    numbered after the portals and links; key["people"] says who is who."""
    d = world.describe(max_objects=0)
    west, east, south, north = _area_of_interest(world, d)
    span = max(east - west, north - south)
    scale = (size - 24) / span
    width = max(64, int((east - west) * scale) + 24)
    height = max(64, int((north - south) * scale) + 24)

    def to_px(x, z):
        return 12 + (x - west) * scale, 12 + (north - z) * scale

    canvas = Canvas(width, height, BACKGROUND)
    step = 10 ** math.floor(math.log10(max(span / 4, 1e-3)))
    gx = math.ceil(west / step) * step
    while gx <= east:
        x, _ = to_px(gx, 0)
        canvas.line(x, 0, x, height - 1, GRID)
        gx += step
    gz = math.ceil(south / step) * step
    while gz <= north:
        _, y = to_px(0, gz)
        canvas.line(0, y, width - 1, y, GRID)
        gz += step
    top = cut if cut is not None else (world.world.top if world.world.top > world.world.bottom else math.inf)
    tex_colour = _texture_colours(world)
    faces = []
    for frame, m, _ in world.frames():
        for mesh in frame.meshes:
            pts = [worldfolder._apply(m, v) for v in mesh.vertices]
            for face in mesh.faces:
                corners = [pts[i] for i in face.vertices if i < len(pts)]
                if len(corners) < 3:
                    continue
                low = min(p[1] for p in corners)
                if low > top:
                    continue
                s = mesh.surfaces[face.surface] if face.surface < len(mesh.surfaces) else None
                base = ((s.colour >> 16) & 255, (s.colour >> 8) & 255, s.colour & 255) if s else (200, 200, 200)
                if s and s.texture:
                    t = tex_colour(s.texture)
                    if t:
                        base = tuple(base[k] * t[k] // 255 for k in range(3))
                # Light faces that look up, darken those that stand on edge, so shapes read.
                ax = (corners[1][0] - corners[0][0], corners[1][1] - corners[0][1], corners[1][2] - corners[0][2])
                bx = (corners[2][0] - corners[0][0], corners[2][1] - corners[0][1], corners[2][2] - corners[0][2])
                n = (ax[1] * bx[2] - ax[2] * bx[1], ax[2] * bx[0] - ax[0] * bx[2], ax[0] * bx[1] - ax[1] * bx[0])
                length = math.sqrt(n[0] ** 2 + n[1] ** 2 + n[2] ** 2) or 1.0
                shade = 0.55 + 0.45 * abs(n[1]) / length
                colour = tuple(int(c * shade) for c in base)
                faces.append((max(p[1] for p in corners), [to_px(p[0], p[2]) for p in corners], colour))
    faces.sort(key=lambda f: f[0])
    for _, pts, colour in faces:
        area = 0.5 * abs(sum(pts[i][0] * pts[i - 1][1] - pts[i - 1][0] * pts[i][1] for i in range(len(pts))))
        if area >= 1.0:
            canvas.polygon(pts, colour)
        else:
            for i in range(len(pts)):
                canvas.line(pts[i - 1][0], pts[i - 1][1], pts[i][0], pts[i][1], colour)
    for w in world.world.walls:
        x0, y0 = to_px(w.x1, w.z1)
        x1, y1 = to_px(w.x2, w.z2)
        canvas.line(x0, y0, x1, y1, WALL, 3)
    key = []
    for kind, items, colour in (("portal", d["portals"], PORTAL), ("web link", d["web_links"], LINK)):
        for p in items:
            n = len(key) + 1
            x, y = to_px(p["at"][0], p["at"][2])
            canvas.dot(int(x), int(y), colour, 4)
            canvas.number(int(x), int(y) - 14, n, colour)
            entry = {"number": n, "kind": kind, "object": p["object"], "at": p["at"]}
            entry.update({"leads_to": p["channel"]} if kind == "portal" else {"address": p["address"]})
            key.append(entry)
    if d["entry"]:
        p, b = d["entry"]["position"], math.radians(d["entry"]["bearing"])
        x, y = to_px(p[0], p[2])
        tip = (x + 18 * math.sin(b), y - 18 * math.cos(b))
        canvas.line(x, y, tip[0], tip[1], ENTRY, 3)
        for side in (-2.5, 2.5):
            canvas.line(tip[0], tip[1], tip[0] - 9 * math.sin(b + side / 3), tip[1] + 9 * math.cos(b + side / 3), ENTRY, 3)
        canvas.dot(int(x), int(y), ENTRY, 4)
    people_key = []
    for i, person in enumerate(people):
        at = person.get("at")
        if not at:
            continue
        x, y = to_px(at[0], at[2])
        if person.get("me"):
            canvas.dot(int(x), int(y), ME, 4)
            if person.get("bearing") is not None:
                b = math.radians(person["bearing"])
                canvas.line(x, y, x + 14 * math.sin(b), y - 14 * math.cos(b), ME, 3)
            people_key.append({"nick": person.get("nick"), "at": list(at), "me": True})
        else:
            colour = PEOPLE[i % len(PEOPLE)]
            n = len(key) + len(people_key) + 1 - sum(1 for p in people_key if p.get("me"))
            canvas.dot(int(x), int(y), colour, 4)
            canvas.number(int(x), int(y) - 14, n, colour)
            people_key.append({"number": n, "nick": person.get("nick"), "at": list(at)})
    return canvas.to_image(), {
        "north": "up", "east": "right", "units_per_pixel": round(1 / scale, 4),
        "area": {"west": round(west, 2), "east": round(east, 2), "south": round(south, 2), "north": round(north, 2)},
        "grid_every": step, "left_out_above_height": None if top == math.inf else round(top, 3),
        "colours": {"walls": "red", "entry point and facing": "yellow arrow", "portals": "magenta, numbered",
                    "web links": "cyan, numbered", "you": "white, with a facing tick",
                    "other avatars": "coloured, numbered (see people)"},
        "numbers": key,
        "people": people_key,
    }


def to_pixels(key, x, z):
    """Where a place in the world falls on the map, for pointing at things."""
    a = key["area"]
    s = 1 / key["units_per_pixel"]
    return 12 + (x - a["west"]) * s, 12 + (a["north"] - z) * s
