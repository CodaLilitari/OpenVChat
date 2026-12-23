"""Studio's orthographic editing camera and software depth buffer. No Tk required."""

from __future__ import annotations

import math
from dataclasses import replace
from functools import lru_cache

from . import build, studio


class Camera:
    """Orthographic room view. Screen right is east when bearing is zero."""

    def __init__(self, width, height, bearing=27., elevation=33., zoom=1., pan=(0., 0.)):
        self.width, self.height = width, height
        self.bearing, self.elevation, self.zoom = bearing, elevation, zoom
        self.c, self.s = math.cos(math.radians(bearing)), math.sin(math.radians(bearing))
        self.up, self.out = math.cos(math.radians(elevation)), math.sin(math.radians(elevation))
        span = 2*studio.GRID*(abs(self.c) + abs(self.s))
        self.unit = max(1., zoom*min((width-44)/span, (height-52)/(span*self.out + 4.5*self.up)))
        self.cx, self.cy = width/2 + pan[0], height/2 + pan[1] + self.unit*2.25*self.up
        self.eye = self.s*self.up, self.out, -self.c*self.up

    def project(self, x, y, z):
        back = z*self.c - x*self.s
        return (self.cx + self.unit*(x*self.c + z*self.s),
                self.cy - self.unit*(y*self.up + back*self.out),
                y*self.out - back*self.up)

    def orbit_pan(self, obj, bearing, elevation):
        """Keep the selected object's midpoint at its original screen position."""
        pivot = obj.x, obj.y + obj.height/2, obj.z
        u, v, _ = self.project(*pivot)
        # Room fit changes the unit scale with bearing and tilt. Reproject in
        # the target view before panning, always from the start of the drag.
        target = Camera(self.width, self.height, bearing, elevation, self.zoom)
        x, y, _ = target.project(*pivot)
        return u-x, v-y

    def plane(self, u, v, height=0.):
        """Intersect a screen ray with an XZ plane at a given world height."""
        right = (u-self.cx)/self.unit
        back = ((self.cy-v)/self.unit - height*self.up)/self.out
        return right*self.c - back*self.s, right*self.s + back*self.c

    def axis_vector(self, axis):
        """Screen displacement for a one-unit step on a world axis."""
        if axis == "X":
            return self.unit*self.c, self.unit*self.s*self.out
        if axis == "Y":
            return 0., -self.unit*self.up
        if axis == "Z":
            return self.unit*self.s, -self.unit*self.c*self.out
        raise ValueError("Choose X, Y or Z.")

    def move(self, obj, axis, dx, dy, snap=False):
        """Move from the initial placement, preserving exact off-axis coordinates."""
        def position(n):
            return round(n/2)*2 if snap else round(n, 2)

        if not dx and not dy:
            return obj
        if axis == "Free":
            right, back = dx/self.unit, -dy/(self.unit*self.out)
            return replace(obj, x=position(obj.x + right*self.c - back*self.s),
                           z=position(obj.z + right*self.s + back*self.c))
        if axis == "Y":
            return self.transform(obj, "Lift", dx, dy) if dy else obj
        # Project the pointer onto the visible axis. Camera tilt stays within
        # 12..75 degrees so neither horizontal axis can be viewed end-on.
        u, v = self.axis_vector(axis)
        step = (dx*u + dy*v)/(u*u + v*v)
        if abs(step) < 1e-9:
            return obj
        if axis == "X":
            return replace(obj, x=position(obj.x + step))
        return replace(obj, z=position(obj.z + step))

    def transform(self, obj, tool, dx, dy):
        """Apply a screen-space handle displacement relative to the initial placement."""
        rise = -dy / (self.unit*self.up)
        if tool == "Lift":
            return replace(obj, y=round(min(4.5-obj.height, max(0., obj.y+rise)), 3))
        if tool == "Height":
            return replace(obj, height=round(min(4.5-obj.y, max(.1, obj.height+rise)), 3))
        if tool == "Turn":
            return replace(obj, turn=round((obj.turn + dx) % 360, 2))
        if tool == "Scale":
            scale = min(2**max(-8., min(8., dx/90.)), (4.5-obj.y)/obj.height)
            return replace(obj, width=round(obj.width*scale, 3), depth=round(obj.depth*scale, 3),
                           height=round(obj.height*scale, 3))
        raise ValueError("Unknown 3D handle.")


@lru_cache(maxsize=256)
def faces(obj, theme):
    """Use the exporter's actual vertices, winding, object transform and surfaces."""
    frame = build.Builder({}).thing(obj.thing(theme), 0)
    m = frame.transform

    def rotate(vector):
        x, y, z = vector
        return tuple(x*m[i] + y*m[4+i] + z*m[8+i] for i in range(3))

    result = []
    for mesh in frame.meshes:
        points = [tuple(a+b for a, b in zip(rotate(v), m[12:15])) for v in mesh.vertices]
        for face in mesh.faces:
            normal = rotate(mesh.normals[face.normals[0]])
            rgb = mesh.surfaces[face.surface].colour
            # Soft northwest skylight, with a little ambient fill for shaded faces.
            nx, ny, nz = normal
            light = .73 + .34*ny - .23*nx - .08*nz
            color = bytes(min(255, round((rgb >> shift & 255)*light)) for shift in (16, 8, 0))
            result.append((normal, tuple(points[i] for i in face.vertices), color))
    return tuple(result)


# Deliberately subdued cutaway colors keep editable geometry and the arrival point clear.
# The client preview shows the full exported textures, palette, walls and ceiling.
FINISHES = {
    "Midnight": ("546b89", "5b7391", "233f60", "324e70", "3a526e"),
    "Courtyard": ("899586", "929d8e", "665341", "806451", "617268"),
    "Gallery": ("aa8060", "b18968", "4b4876", "605a87", "775843"),
}


class View:
    """RGB scene with a per-pixel index of the nearest visible object."""

    def __init__(self, camera, objects, theme, selected=None):
        self.camera = camera
        self.width, self.height = camera.width, camera.height
        n = self.width*self.height
        self.pixels = bytearray(b"\x13\x24\x39")*n
        self.indices = [None]*n
        self.depth = [-math.inf]*n
        self.selected = selected
        self.selection_rows = {}
        self._room(objects, theme)
        for i, obj in enumerate(objects):
            for normal, points, color in faces(obj, theme):
                if sum(a*b for a, b in zip(normal, camera.eye)) > 1e-7:
                    self._fill(points, color, i)
        if selected is not None:
            self._outline(selected)
        del self.depth

    def pick(self, x, y):
        if 0 <= x < self.width and 0 <= y < self.height:
            return self.indices[int(y)*self.width + int(x)]
        return None

    def ppm(self):
        return b"P6\n%d %d\n255\n" % (self.width, self.height) + self.pixels

    def _fill(self, vertices, rgb, index=None):
        """Clip convex faces to scanlines. Orthographic camera depth is linear."""
        points = [self.camera.project(*v) for v in vertices]
        y0 = max(0, math.ceil(min(v[1] for v in points)-.5))
        y1 = min(self.height, math.ceil(max(v[1] for v in points)-.5))
        if y1 <= y0:
            return
        rows = [[] for _ in range(y1-y0)]
        for (x, y, d), (u, v, e) in zip(points, points[1:]+points[:1]):
            if v < y:
                x, y, d, u, v, e = u, v, e, x, y, d
            if y == v:
                continue
            for j in range(max(y0, math.ceil(y-.5)), min(y1, math.ceil(v-.5))):
                t = (j+.5-y)/(v-y)
                rows[j-y0].append((x+t*(u-x), d+t*(e-d)))
        for row, endpoints in enumerate(rows, y0):
            if len(endpoints) < 2:
                continue
            (a, near), (b, far) = min(endpoints), max(endpoints)
            left, right = max(0, math.ceil(a-.5)), min(self.width, math.ceil(b-.5))
            if left >= right:
                continue
            offset = self.width*row + left
            count = right-left
            if index is None:
                self.pixels[offset*3:(offset+count)*3] = rgb*count
                continue
            if index == self.selected:
                lo, hi = self.selection_rows.get(row, (left, right))
                self.selection_rows[row] = min(lo, left), max(hi, right)
            step = (far-near)/(b-a)
            value = near + (left+.5-a)*step
            for pixel in range(offset, offset+count):
                if value >= self.depth[pixel]:
                    self.depth[pixel] = value
                    self.indices[pixel] = index
                    self.pixels[3*pixel:3*pixel+3] = rgb
                value += step

    def _outline(self, selected):
        w = self.width
        ids = self.indices
        # Only walk the selected object's projected bounds, even on large displays.
        for row, (left, right) in self.selection_rows.items():
            for i in range(row*w+left, row*w+right):
                if ids[i] == selected and (i < w or i >= len(ids)-w or i % w in (0, w-1) or
                                            ids[i-w] != selected or ids[i+w] != selected or
                                            ids[i-1] != selected or ids[i+1] != selected):
                    self.pixels[3*i:3*i+3] = b"\xff\xff\xff"

    def _room(self, objects, theme):
        """Show the two rear walls. Leave the front open from every orbit angle."""
        g = studio.GRID
        a, b, wall, accent, shadow = map(bytes.fromhex, FINISHES[theme])
        back = g if self.camera.c >= 0 else -g
        side = -g if self.camera.s >= 0 else g
        for i in range(-g, g, 2):
            for lo, hi, color in ((0, 4.5, wall), (.2, 4.2, accent), (4.38, 4.5, b)):
                stop = i+2 if color != accent else i+1.94
                self._fill([(i, lo, back), (stop, lo, back), (stop, hi, back), (i, hi, back)], color)
                self._fill([(side, lo, i), (side, lo, stop), (side, hi, stop), (side, hi, i)], color)
        for i in range(-g, g, 2):
            for j in range(-g, g, 2):
                self._fill([(i, 0, j), (i+2, 0, j), (i+2, 0, j+2), (i, 0, j+2)],
                           a if (i+j) % 4 else b)
        for obj in objects:
            for _, points, _ in faces(obj, theme):
                self._fill([(min(g, x+.42*y), 0, min(g, z+.21*y)) for x, y, z in points], shadow)
        x, z = studio.position(studio.ENTRY)
        gold = bytes.fromhex("ffda66")
        self._fill([(x-.12, 0, z-.72), (x+.12, 0, z-.72), (x+.12, 0, z), (x-.12, 0, z)], gold)
        self._fill([(x-.48, 0, z-.08), (x+.48, 0, z-.08), (x, 0, z+.78)], gold)
