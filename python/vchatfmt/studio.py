"""Local, dependency-free authoring operations used by OpenVChat Studio."""
from __future__ import annotations

import base64
import json
import math
import re
import tempfile
import unicodedata
from collections import Counter
from dataclasses import asdict, dataclass, replace
from pathlib import Path

from . import avatar, build, image, mapview, procedural, quantize, worldfolder

# Coordinates on the plan are column and row, north at the top.
GRID = 9
ENTRY = (4, 8)
CHARACTER_COLORS = {"cloak": "#2e2666", "tunic": "#4c3e8e", "trim": "#e4bc5c",
                    "hair": "#1c1834", "skin": "#ecceba", "glow": "#7ee2ff", "eyes": "#4ac2f4"}
START = {(2, 2): "Column", (6, 2): "Column", (4, 2): "Spire",
         (4, 5): "Arch", (1, 6): "Block", (7, 6): "Block"}
SHAPES = {
    "Column": dict(kind="column", radius=0.47, height=3.8),
    "Block": dict(kind="box", size=[1.45, 1.1, 1.45]),
    "Spire": dict(kind="pyramid", radius=0.8, height=2.6),
    "Arch": dict(kind="arch", width=1.95, height=3.3, thickness=0.24, depth=0.55),
}
# Floor and wall tiles, then the surface of each object in SHAPES order.
THEMES = {
    "Midnight": ("marble", "starfield", "#98cde7", "#9874dc", "#57dab4", "#f0c269"),
    "Courtyard": ("stone", "wood", "#e6dfbb", "#af7647", "#b1dc7f", "#f7b682"),
    "Gallery": ("wood", "stained_glass", "#e1ad55", "#d5785e", "#95cbe7", "#e7d9cc"),
}


def position(cell):
    col, row = cell
    return [2 * (col - GRID // 2), 2 * (GRID // 2 - row)]


def check_name(name):
    """Require one portable folder name, in any language, including when reopening a project."""
    def fits(c):
        return c.isalnum() or c in " _-\u200d" or unicodedata.category(c) in ("Mn", "Mc", "So", "Sk")
    if (not isinstance(name, str) or not 1 <= len(name) <= 40 or not all(map(fits, name))
            or name[0] in " _-" or name.endswith(" ")
            or re.fullmatch(r"CON|PRN|AUX|NUL|(COM|LPT)[\d¹²³]", name, re.I)):
        raise ValueError("Use a world name of 1–40 letters in any language, digits, emoji, spaces, dashes or "
                         "underscores. Start with a letter or digit and avoid names that Windows reserves, such as CON.")


def read_plan(data):
    """Accept Studio's small grid format only. It never supplies file paths."""
    if not isinstance(data, dict) or data.get("studio") != 1:
        raise ValueError("Choose a studio.json file saved by OpenVChat Studio.")
    check_name(data.get("name"))
    if (data.get("theme") not in tuple(THEMES) or type(data.get("sound")) is not bool
            or not isinstance(data.get("objects"), list)):
        raise ValueError("The plan needs a theme, sound preference and object list.")
    cells = {}
    for item in data["objects"]:
        if not isinstance(item, list) or len(item) != 3:
            raise ValueError("Each object needs a column, row and type.")
        col, row, kind = item
        if (type(col) is not int or type(row) is not int or not 0 <= col < GRID
                or not 0 <= row < GRID or (col, row) in cells or (col, row) == ENTRY
                or kind not in tuple(SHAPES)):
            raise ValueError(f"Invalid object or occupied square at {col}, {row}.")
        cells[col, row] = kind
    return cells


def make_plan(name, theme, sound, cells):
    return {"studio": 1, "name": name, "theme": theme, "sound": sound,
            "objects": [[col, row, cells[col, row]] for col, row in sorted(cells)]}


@dataclass(frozen=True)
class Placement:
    """One independent object. x/z are the floor position and y is the base height."""
    kind: str
    x: float
    z: float
    width: float
    height: float
    depth: float
    y: float = 0
    turn: float = 0
    solid: bool = True
    color: str = ""

    @classmethod
    def new(cls, kind, x, z):
        shape = SHAPES[kind]
        if kind == "Block":
            w, h, d = shape["size"]
        elif kind == "Arch":
            w, h, d = shape["width"], shape["height"], shape["depth"]
        else:
            w, h, d = shape["radius"] * 2, shape["height"], shape["radius"] * 2
        return cls(kind, x, z, w, h, d)

    def footprint(self):
        """Return ordered vertices in the builder's east/north coordinate system."""
        w, d = self.width / 2, self.depth / 2
        if self.kind in ("Column", "Spire"):
            n = 12 if self.kind == "Column" else 4
            corners = [(w * math.sin(math.tau*i/n), w * math.cos(math.tau*i/n)) for i in range(n)]
        else:
            corners = [(-w, -d), (w, -d), (w, d), (-w, d)]
        angle = math.radians(self.turn)
        c, s = math.cos(angle), math.sin(angle)
        return [(self.x + c*x + s*z, self.z - s*x + c*z) for x, z in corners]

    def validate(self):
        if self.kind not in tuple(SHAPES) or type(self.solid) is not bool:
            raise ValueError("Choose a recognized shape and collision setting.")
        if not isinstance(self.color, str) or (self.color and not re.fullmatch("#[0-9a-fA-F]{6}", self.color)):
            raise ValueError("A custom color should look like #387aef.")
        values = self.x, self.y, self.z, self.turn, self.width, self.height, self.depth
        if any(type(v) not in (float, int) or not -36000 <= v <= 36000 for v in values):
            raise ValueError("Positions, size and rotation must be finite numbers in range.")
        if min(self.width, self.depth, self.height) < .1 or self.y < 0 or self.y + self.height > 4.5:
            raise ValueError("Use sizes of at least 0.1 and keep the object between heights 0 and 4.5.")
        if self.kind in ("Column", "Spire") and self.width != self.depth:
            raise ValueError("Columns and spires use the same width and depth.")
        if self.kind == "Arch" and (self.width < 1 or self.height < self.width / 2 + .5):
            raise ValueError("An arch needs width ≥ 1 and height ≥ half its width plus 0.5.")
        corners = self.footprint()
        if any(max(abs(x), abs(z)) > GRID + 1e-8 for x, z in corners):
            raise ValueError("Keep the whole object inside the room. Move it away from the wall or reduce its size.")
        x, z = position(ENTRY)
        if (min(a for a, _ in corners) - .3 <= x <= max(a for a, _ in corners) + .3
                and min(b for _, b in corners) - .3 <= z <= max(b for _, b in corners) + .3):
            raise ValueError("Leave the yellow arrival arrow clear.")

    def thing(self, theme):
        self.validate()
        surface = self.color or THEMES[theme][2 + list(SHAPES).index(self.kind)]
        item = dict(SHAPES[self.kind], at=[self.x, self.y, self.z], turn=self.turn,
                    solid=self.solid, surface=surface)
        if self.kind == "Block":
            item.update(size=[self.width, self.height, self.depth])
        elif self.kind == "Arch":
            item.update(width=self.width, height=self.height, depth=self.depth,
                        thickness=min(.24, self.width * .18))
        else:
            item.update(radius=self.width / 2, height=self.height)
        return item


def free_plan(name, theme, sound, objects):
    return {"studio": 2, "name": name, "theme": theme, "sound": sound,
            "objects": [asdict(obj) for obj in objects]}


def read_objects(plan):
    if not isinstance(plan, dict) or type(plan.get("studio")) is not int or plan["studio"] not in (1, 2):
        raise ValueError("Choose a Studio plan (version 1 or 2).")
    if plan["studio"] == 1:
        return [Placement.new(kind, *position(cell)) for cell, kind in read_plan(plan).items()]
    check_name(plan.get("name"))
    if (plan.get("theme") not in tuple(THEMES) or type(plan.get("sound")) is not bool
            or not isinstance(plan.get("objects"), list)):
        raise ValueError("The plan needs a theme, sound preference and object list.")
    objects = []
    for i, item in enumerate(plan["objects"], 1):
        try:
            obj = Placement(**item)
            obj.validate()
        except (ValueError, TypeError) as exc:
            raise ValueError(f"Object {i} is invalid. {exc}") from exc
        objects.append(obj)
    return objects


def save_plan(path, plan):
    read_objects(plan)
    path = Path(path)
    if path.suffix.lower() != ".json":
        raise ValueError("Choose a plan name ending in .json.")
    with path.open("x", encoding="utf-8") as stream:
        stream.write(json.dumps(plan, indent=2) + "\n")


def inspect(path):
    world = worldfolder.open_world(path)
    problems = world.check()
    picture, key = mapview.draw(world, size=768)
    details = ["Checks passed." if not problems else "Check these items:", *problems,
               "", world.narrate(), "", "North is up. Red lines mark walls. The yellow arrow marks arrival."]
    for n in key["numbers"]:
        details.append(f"{n['number']}. {n['object']}  →  {n.get('leads_to') or n.get('address')}")
    return Path(world.wdb_path), image.to_png(picture), "\n".join(details), problems


def export_world(parent, plan):
    """Build in a fresh sibling, check the actual files, then reveal the new world."""
    objects = read_objects(plan)
    parent = Path(parent)
    target = parent / plan["name"]
    if target.exists():
        raise FileExistsError(f"{target} already exists. Change the world name to save a new copy.")
    floor, wall = THEMES[plan["theme"]][:2]
    room = dict(kind="room", name="hall", size=[GRID * 2, 4.5, GRID * 2],
                floor=floor, walls=wall, tile=4.5)
    things = [room, *(obj.thing(plan["theme"]) for obj in objects)]
    with tempfile.TemporaryDirectory(dir=parent, prefix=".studio-") as tmp:
        stage = Path(tmp) / target.name
        textures = {}
        for tile in (floor, wall):
            src = Path(tmp) / (tile + ".png")
            image.save_png(procedural.generate_texture(tile, 64, 64), src)
            textures[tile] = str(src)
        spec = {"entry": {"at": position(ENTRY)}, "about": plan["name"],
                "background": "#142139", "textures": textures, "things": things}
        if plan["sound"]:
            spec["sounds"] = {"enter": "preset:chime_enter", "collide": "preset:soft_thud"}
        build.build_world(spec, stage)
        save_plan(stage / "studio.json", plan)
        wdb, png, report, problems = inspect(stage)
        if problems:
            raise ValueError("World checks failed.\n" + "\n".join(problems))
        if target.exists():
            raise FileExistsError(f"{target} already exists. Choose a new name.")
        stage.rename(target)
        return target / wdb.relative_to(stage), png, report, problems


def make_avatar(colors, accessory, path=None):
    if path is None:
        pictures = procedural.render_character_frames(colors, accessory)
    else:
        picture = image.load(path, key_green=True)
        if picture.average_colour() is None:
            raise ValueError("This image is transparent. Pure green is invisible in V-Chat.")
        pictures = [picture]
    return avatar_preview(avatar.from_pictures(pictures))


def avatar_preview(result):
    issues = result.problems()
    if issues:
        raise ValueError("\n".join(issues))
    frames = [image.to_png(image.from_indexed(frame, key_green=True)) for frame in result.frames()]
    return avatar.to_png(result), frames


@dataclass(frozen=True)
class AvatarProject:
    """One applied costume and the exact public strip, including hand-edited poses."""
    png: bytes
    colors: dict[str, str]
    accessory: str
    kind: str
    frame: int
    gesture: int
    # One flag per pixel. Older projects have no flags and retain their original format.
    protected: bytes | None = None

    def same_artwork(self, other):
        return (self.png, self.colors, self.accessory, self.kind, self.protected) == (
            other.png, other.colors, other.accessory, other.kind, other.protected)

    def validate(self):
        if (not isinstance(self.colors, dict) or self.colors.keys() != CHARACTER_COLORS.keys()
                or any(not isinstance(c, str) or not re.fullmatch(r"#[0-9a-fA-F]{6}", c)
                       or c.lower() == "#00ff00" for c in self.colors.values())):
            raise ValueError("The project needs seven visible character colors.")
        if (self.accessory not in ("lantern", "orb", "none")
                or self.kind not in ("character", "picture", "edited")
                or type(self.frame) is not int or not 0 <= self.frame < avatar.FRAME_COUNT
                or type(self.gesture) is not int or not 0 <= self.gesture < len(avatar.GESTURES)):
            raise ValueError("Invalid accessory, avatar type, frame or gesture.")
        if self.protected is not None and (self.kind != "edited" or not isinstance(self.protected, bytes)
                                           or len(self.protected) != avatar.WIDTH * avatar.HEIGHT
                                           or max(self.protected) > 1):
            raise ValueError("The saved pose edits are invalid.")

    def edited(self, png, *, whole_frame=False):
        """Mark changed pixels, including erasures. Replacements own the whole pose."""
        mask = self.edit_mask()
        if mask is None:
            return replace(self, png=png)
        flags = bytearray(mask)
        size = avatar.FRAME_SIZE ** 2
        start = self.frame * size
        if whole_frame:
            flags[start:start+size] = b"\x01" * size
        else:
            old = avatar.read(self.png).frame(self.frame)
            new = avatar.read(png).frame(self.frame)
            for i, (a, b) in enumerate(zip(old.pixels, new.pixels)):
                if old.palette[a] != new.palette[b]:
                    flags[start+i] = 1
        return replace(self, png=png, kind="edited", protected=bytes(flags))

    def edit_mask(self):
        if self.protected is not None:
            return self.protected
        if self.kind == "character":
            return bytes(avatar.WIDTH * avatar.HEIGHT)
        if self.kind == "picture":
            return None
        # Earlier Studio builds saved only the final strip. Infer changes by visible
        # color, never by index. Require a matching pose before inferring a starter.
        base = avatar.from_pictures(procedural.render_character_frames(self.colors, self.accessory))
        current = avatar.read(self.png)
        mask = bytes(base.image.palette[a] != current.image.palette[b]
                     for a, b in zip(base.image.pixels, current.image.pixels))
        size = avatar.FRAME_SIZE ** 2
        if all(any(mask[i:i+size]) for i in range(0, len(mask), size)):
            return None
        return mask

    def save(self, path):
        """Store fixed-size indexed pixels. Source pictures can be moved or deleted."""
        self.validate()
        path = Path(path)
        if path.suffix.lower() != ".json":
            raise ValueError("Choose an avatar project name ending in .json.")
        strip = avatar.read(self.png)
        if strip.problems():
            raise ValueError("\n".join(strip.problems()))
        data = dict(studio_avatar=1, colors=self.colors, accessory=self.accessory, kind=self.kind,
                    frame=self.frame, gesture=self.gesture, palette=strip.image.palette,
                    pixels=base64.b64encode(strip.image.pixels).decode("ascii"))
        if self.protected is not None:
            packed = bytes(sum(self.protected[i+j] << j for j in range(8))
                           for i in range(0, len(self.protected), 8))
            data["protected"] = base64.b64encode(packed).decode("ascii")
        with path.open("x", encoding="utf-8") as stream:
            stream.write(json.dumps(data, indent=2) + "\n")

    @classmethod
    def load(cls, path):
        with Path(path).open("rb") as stream:
            raw = stream.read(524289)
        if len(raw) > 524288:
            raise ValueError("This file is too large for a Studio avatar project.")
        data = json.loads(raw)
        if (not isinstance(data, dict) or type(data.get("studio_avatar")) is not int
                or data["studio_avatar"] != 1):
            raise ValueError("Choose an avatar project saved by OpenVChat Studio.")
        palette, pixels = data.get("palette"), data.get("pixels")
        if (not isinstance(palette, list) or not 1 <= len(palette) <= 256
                or any(not isinstance(rgb, list) or len(rgb) != 3
                       or any(type(c) is not int or not 0 <= c <= 255 for c in rgb) for rgb in palette)
                or list(avatar.TRANSPARENT) not in palette or not isinstance(pixels, str)):
            raise ValueError("The avatar palette or frame data is missing or invalid.")
        pixels = base64.b64decode(pixels, validate=True)
        if len(pixels) != avatar.WIDTH * avatar.HEIGHT or max(pixels) >= len(palette):
            raise ValueError("The avatar needs twenty complete indexed frames.")
        strip = avatar.Avatar(avatar.IndexedImage(avatar.WIDTH, avatar.HEIGHT, bytearray(pixels),
                                                   [tuple(c) for c in palette]))
        protected = None
        if "protected" in data:
            value = data["protected"]
            if not isinstance(value, str):
                raise ValueError("The saved pose edits are invalid.")
            packed = base64.b64decode(value, validate=True)
            if len(packed) * 8 != len(pixels):
                raise ValueError("The saved pose edits have the wrong size.")
            protected = bytes((b >> bit) & 1 for b in packed for bit in range(8))
        project = cls(avatar.to_png(strip), data.get("colors"), data.get("accessory"),
                      data.get("kind"), data.get("frame"), data.get("gesture"), protected)
        project.validate()
        return project


def update_costume(project, colors, accessory):
    """Rebuild the starter underneath the protected pixels, using one shared palette."""
    mask = project.edit_mask()
    if mask is None:
        raise ValueError("Cannot identify an unchanged starter pose in this picture or older project. "
                         "Revert to keep the original artwork and edit its poses individually.")
    old = avatar.read(project.png).image
    fresh = avatar.from_pictures(procedural.render_character_frames(colors, accessory))
    new = fresh.image
    # Reserve transparency and exact painted colors first. Only generated pixels can
    # be approximated if the combined artwork needs more than 256 colors.
    protected = {old.palette[p] for p, keep in zip(old.pixels, mask) if keep}
    palette = [avatar.TRANSPARENT] + sorted(protected - {avatar.TRANSPARENT})
    counts = Counter(p for p, keep in zip(new.pixels, mask) if not keep)
    for p, _ in counts.most_common():
        if len(palette) == 256:
            break
        if new.palette[p] not in palette:
            palette.append(new.palette[p])
    indices = {rgb: i for i, rgb in enumerate(palette)}
    for p in counts:
        rgb = new.palette[p]
        if rgb not in indices:
            indices[rgb] = min(range(1, len(palette)),
                               key=lambda i: sum((a-b)**2 for a, b in zip(rgb, palette[i])))
    new.pixels[:] = bytes(indices[old.palette[a] if keep else new.palette[b]]
                          for a, b, keep in zip(old.pixels, new.pixels, mask))
    new.palette[:] = palette
    preview = avatar_preview(fresh)
    return preview, replace(project, png=preview[0], colors=colors, accessory=accessory,
                            kind="edited", protected=mask)


class PosePaint:
    """A single indexed pose. History stores one frame and its palette per stroke."""
    size = avatar.FRAME_SIZE
    widths = (1, 3, 5, 9, 15)

    def __init__(self, png, index):
        self.original = png
        strip = avatar.read(png)
        if strip.problems():
            raise ValueError("\n".join(strip.problems()))
        self.frame = strip.frame(index)
        self.offset = index * len(self.frame.pixels)
        # Never change a color used by another pose, or surrender the transparency key.
        self.reserved = set(strip.image.pixels[:self.offset])
        self.reserved.update(strip.image.pixels[self.offset + len(self.frame.pixels):])
        self.reserved.update(strip.transparent_indices())
        self.initial = self.snapshot()
        self.history, self.future = [], []
        self.stroke = None

    def snapshot(self):
        return bytes(self.frame.pixels), tuple(self.frame.palette)

    def restore(self, state):
        self.frame.pixels[:] = state[0]
        self.frame.palette[:] = state[1]

    def resolve(self, rgb):
        """Return an index and the actual color a brush stroke would produce."""
        palette = self.frame.palette
        if rgb is None:
            rgb = avatar.TRANSPARENT
        elif (not isinstance(rgb, tuple) or len(rgb) != 3 or rgb == avatar.TRANSPARENT
              or any(type(n) is not int or not 0 <= n < 256 for n in rgb)):
            raise ValueError("Choose a visible color. Use Erase to make pixels transparent.")
        if rgb in palette:
            return palette.index(rgb), rgb
        if len(palette) < 256:
            return len(palette), rgb
        used = self.reserved.union(self.frame.pixels)
        for i in range(256):
            if i not in used:
                return i, rgb
        opaque = [i for i, c in enumerate(palette) if c != avatar.TRANSPARENT]
        if not opaque:
            raise ValueError("This palette contains only transparent colors. Choose another avatar.")
        nearest = min(opaque, key=lambda i: sum((a-b)**2 for a, b in zip(rgb, palette[i])))
        return nearest, palette[nearest]

    def sample(self, x, y):
        if not (0 <= x < self.size and 0 <= y < self.size):
            raise ValueError("Choose a pixel inside this pose.")
        rgb = self.frame.palette[self.frame.pixels[y * self.size + x]]
        return None if rgb == avatar.TRANSPARENT else rgb

    def begin(self, x, y, color, width=1, fill=False):
        self.finish()
        self.sample(x, y)
        if type(width) is not int or width not in self.widths:
            raise ValueError("Choose an available brush size.")
        i, rgb = self.resolve(color)
        self.stroke = self.snapshot()
        self.frame.palette[i:i+1] = [rgb]
        self.ink, self.radius = i, width // 2
        self.last = x, y
        if fill:
            self.flood(x, y)
            self.finish()
        else:
            self.extend(x, y)

    def flood(self, x, y):
        """Flood only the four-connected region that matches the original color."""
        pixels, palette = self.frame.pixels, self.frame.palette
        start = self.size*y + x
        match = palette[pixels[start]]
        if match == palette[self.ink]:
            return
        todo = [start]
        while todo:
            p = todo.pop()
            if palette[pixels[p]] != match:
                continue
            pixels[p] = self.ink
            if p % self.size:
                todo.append(p-1)
            if p % self.size != self.size-1:
                todo.append(p+1)
            if p >= self.size:
                todo.append(p-self.size)
            if p < len(pixels)-self.size:
                todo.append(p+self.size)

    def extend(self, x, y):
        """Interpolate between pointer events so a fast drag draws a continuous line."""
        if self.stroke is None:
            return
        if not (0 <= x < self.size and 0 <= y < self.size):
            self.last = None
            return
        ax, ay = self.last or (x, y)
        dx, dy = x-ax, y-ay
        steps = max(abs(dx), abs(dy), 1)
        r = self.radius
        for step in range(steps+1):
            u, v = round(ax+dx*step/steps), round(ay+dy*step/steps)
            left, right = max(0, u-r), min(self.size, u+r+1)
            line = bytes([self.ink]) * (right-left)
            for row in range(max(0, v-r), min(self.size, v+r+1)):
                start = row * self.size
                self.frame.pixels[start+left:start+right] = line
        self.last = x, y

    def finish(self):
        if self.stroke is not None and self.snapshot() != self.stroke:
            self.history = self.history[-99:] + [self.stroke]
            self.future.clear()
        self.stroke = None

    def undo(self, redo=False):
        self.finish()
        source, target = (self.future, self.history) if redo else (self.history, self.future)
        if source:
            target.append(self.snapshot())
            self.restore(source.pop())

    def result(self):
        self.finish()
        strip = avatar.read(self.original)
        strip.image.palette[:] = self.frame.palette
        strip.image.pixels[self.offset:self.offset+len(self.frame.pixels)] = self.frame.pixels
        return avatar_preview(strip)


def edit_frame(png, index, *, source=None, path=None):
    """Mirror, copy or replace one frame. Preserve colors used by all other frames."""
    av = avatar.read(png)
    dst = av.frame(index)
    if source is not None:
        dst = av.frame(source)
    elif path:
        pic = image.load(path, key_green=True)
        if (pic.width, pic.height) == (avatar.WIDTH, avatar.HEIGHT):
            raise ValueError("Use a PNG or GIF loads a full avatar strip. Choose just one picture for this frame.")
        if pic.average_colour() is None:
            raise ValueError("The replacement image is invisible. V-Chat treats pure green as transparent.")
        # A single 128-square frame keeps its painted margins. Fit other sizes to the canvas.
        ratio = min(dst.width / pic.width, dst.height / pic.height)
        patch = quantize.to_indexed(pic.resized(max(1, round(pic.width * ratio)), max(1, round(pic.height * ratio))))
        green = av.transparent_indices()[0]
        dst.pixels[:] = bytes([green]) * len(dst.pixels)
        palette = av.image.palette
        offsets = {}
        for i, rgb in enumerate(patch.palette):
            if rgb not in palette and len(palette) < 256:
                palette.append(rgb)
            if rgb in palette:
                offsets[i] = palette.index(rgb)
            else:
                # A full shared palette has no spare slots. Keep opaque pixels opaque.
                offsets[i] = min((j for j, c in enumerate(palette) if c != avatar.TRANSPARENT),
                                 key=lambda j: sum((a-b)**2 for a, b in zip(rgb, palette[j])))
        x = (dst.width - patch.width) // 2
        for y in range(patch.height):
            row = (dst.height - patch.height + y) * dst.width + x
            dst.pixels[row:row + patch.width] = bytes(offsets[i] for i in patch.row(y))
    else:
        for y in range(dst.height):
            dst.pixels[y*dst.width:(y+1)*dst.width] = dst.row(y)[::-1]
    start = index * len(dst.pixels)
    av.image.pixels[start:start + len(dst.pixels)] = dst.pixels
    return avatar_preview(av)


def save_png(path, data):
    path = Path(path)
    if path.suffix.lower() != ".png":
        raise ValueError("Choose a file name ending in .png.")
    try:
        with path.open("xb") as stream:
            stream.write(data)
    except FileExistsError:
        raise FileExistsError(f"{path.name} already exists. Choose a new name.") from None
