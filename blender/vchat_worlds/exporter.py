"""Writes the Blender scene as a V-Chat world folder: Data, Images and Sounds."""
import json
import os
import re
import shutil

import bpy
import numpy as np

from . import space, textures
from .vchatfmt import gif, hotlinks, letters, palette as vpalette, png8, quantize, wdb

TRAILING_COPY = re.compile(r"\.\d{3}$")
ANIM = re.compile(r"^anim\d{4}", re.IGNORECASE)
PORTAL = re.compile(r"^portal\d", re.IGNORECASE)
QUALITY = {"WIRE": wdb.QUALITY_WIREFRAME, "UNLIT": wdb.QUALITY_UNLIT, "FLAT": wdb.QUALITY_FLAT,
           "GOURAUD": wdb.QUALITY_GOURAUD}
GEOMETRY = {"MESH", "CURVE", "SURFACE", "META", "FONT"}
LIGHT_KIND = {"POINT": wdb.LIGHT_POINT, "SUN": wdb.LIGHT_DIRECTIONAL, "SPOT": wdb.LIGHT_SPOT}
CAMERA_NAMES = {"ENTRY": "avatar", "OVERVIEW": "camera1"}
SKIPPED_ROLES = {"WALL", "WALLS", "TOP", "BOTTOM", "IGNORE"}
MAX_CORNERS = 32            # longer flat polygons are split into triangles all the same
CLIENT_TEXTURE_LIMIT = 512  # the client resamples textures (or animation frames) over this size itself


def _colour(rgb, alpha=255):
    r, g, b = (max(0, min(255, int(round(c * 255)))) for c in rgb[:3])
    return (alpha << 24) | (r << 16) | (g << 8) | b


def own_name(obj):
    """The name an object goes by in V-Chat, before any changes the export needs."""
    if obj.vchat.name or obj.get("vchat_imported"):
        return obj.vchat.name
    return TRAILING_COPY.sub("", obj.name)


def role_of(obj):
    role = obj.vchat.role
    if role != "AUTO":
        return role
    low = own_name(obj).lower()
    if obj.type == "CAMERA" and low == "avatar":
        return "ENTRY"
    if obj.type == "CAMERA" and low == "camera1":
        return "OVERVIEW"
    if low.startswith("_cdymax"):
        return "TOP"
    if low.startswith("_cdymin"):
        return "BOTTOM"
    if low.startswith("_cd"):
        return "WALL"
    if obj.type == "LIGHT":
        return "LIGHT"
    return "NORMAL"


def _order(obj):
    return (obj.get("vchat_order", 1 << 30), obj.name)


def flat_and_convex(points):
    """True when a polygon's corners (an n x 3 array, in order) lie in one plane and turn one way."""
    n = len(points)
    if n == 3:
        return True
    normal = np.cross(points, np.roll(points, -1, axis=0)).sum(axis=0)
    length = float(np.sqrt((normal ** 2).sum()))
    size = float((points.max(axis=0) - points.min(axis=0)).max())
    if length <= 1e-12 or size <= 0.0:
        return False
    normal /= length
    if np.abs((points - points.mean(axis=0)) @ normal).max() > 1e-4 * size:
        return False
    edges = np.roll(points, -1, axis=0) - points
    turns = np.cross(edges, np.roll(edges, -1, axis=0)) @ normal
    return bool((turns >= -1e-9 * size * size).all())


class WorldExporter:
    def __init__(self, context, folder, keep_polygons=True):
        self.context = context
        self.scene = context.scene
        self.settings = self.scene.vchat
        self.folder = folder
        self.keep_polygons = keep_polygons
        self.depsgraph = context.evaluated_depsgraph_get()
        self.notes = []
        self.images = {}            # Blender image -> exported file name
        self.image_frames = {}      # Blender image -> animation frames stacked in it
        self.used_names = set()
        self.names = {}             # object -> V-Chat frame name
        self.exported = set()
        self.counts = {"frames": 0, "meshes": 0, "faces": 0, "textures": 0, "walls": 0, "links": 0}

    # ---- names ---------------------------------------------------------------------------------

    def name_of(self, obj):
        if obj in self.names:
            return self.names[obj]
        v = obj.vchat
        name = own_name(obj)
        if v.anim_frames > 0:
            prefix = "anim%02d%02d" % (min(v.anim_frames, 99), min(max(v.anim_period, 1), 99))
            if not name.lower().startswith(prefix):
                name = prefix + (name[8:] if ANIM.match(name) else name)
        if v.link == "PORTAL" and v.walk_in and not PORTAL.match(name):
            self.notes.append(f"{obj.name}: walking in only works for objects named portal and a digit, "
                              f"such as portal01; clicking still works")
        while len(letters.write(name)) > 255:
            name = name[:-1]
        self.names[obj] = name
        return name

    # ---- materials and textures ----------------------------------------------------------------

    def texture_name(self, image, frames):
        if image in self.images:
            if self.image_frames.get(image, 0) != frames and frames > 1:
                if self.image_frames.get(image, 0) > 1:
                    self.notes.append(f"{image.name} is animated with different frame counts; "
                                      f"using {self.image_frames[image]}")
                else:
                    self.image_frames[image] = frames
            return self.images[image]
        ext = ".gif" if self.settings.texture_format == "GIF" else ".png"
        base = os.path.splitext(image.get("vchat_texture") or image.name)[0]
        base = re.sub(r'[<>:"/\\|?*\x00-\x1f]+', "_", base).strip(" .") or "texture"   # what Windows forbids
        name, n = base + ext, 1
        while name.lower() in self.used_names:
            n += 1
            name = f"{base}_{n}{ext}"
        self.used_names.add(name.lower())
        self.images[image] = name
        self.image_frames[image] = frames
        return name

    def surface(self, mat, frames):
        if mat is None:
            return wdb.Surface(colour=0xFFFFFFFF)
        image = None
        tree = getattr(mat, "node_tree", None)
        if tree:
            for node in tree.nodes:
                if node.type == "TEX_IMAGE" and node.image is not None:
                    image = node.image
                    break
        if "vchat_colour" in mat:
            colour = int(mat["vchat_colour"]) & 0xFFFFFFFF
        elif image is not None:
            colour = 0xFFFFFFFF
        else:
            colour = _colour(textures.to_srgb(mat.diffuse_color))
        if image is not None:
            texture = self.texture_name(image, frames)
        else:
            texture = str(mat.get("vchat_texture", ""))
            if texture:
                self.notes.append(f"{mat.name}: its texture {texture} was missing on import; "
                                  f"the world still names it, so put the file in Images")
        s = wdb.Surface(colour=colour, texture=texture)
        if "vchat_material" in mat:
            flag, unused, power = mat["vchat_material"]
            s.material_flag, s.material_unused, s.specular_power = int(flag), float(unused), float(power)
        return s

    def prepare_texture(self, image, name, rgba):
        frames = max(1, self.image_frames.get(image, 1))
        h, w = rgba.shape[:2]
        frame_h = h // frames
        if frame_h < 1:
            self.notes.append(f"{name}: too short to hold {frames} animation frames")
            frames, frame_h = 1, h
        if image.get("vchat_texture") and textures.power_of_two(w, CLIENT_TEXTURE_LIMIT) == w \
                and textures.power_of_two(frame_h, CLIENT_TEXTURE_LIMIT) == frame_h and frame_h * frames == h:
            return rgba             # a texture from a V-Chat world keeps the size it had
        limit = int(self.settings.texture_size)
        w2, h2 = textures.power_of_two(w, limit), textures.power_of_two(frame_h, limit)
        if (w2, h2) == (w, frame_h) and frame_h * frames == h:
            return rgba
        bands = [textures.resize(rgba[i * h // frames:(i + 1) * h // frames], w2, h2) for i in range(frames)]
        what = f"{frames} frames of {w2} x {h2}" if frames > 1 else f"{w2} x {h2}"
        self.notes.append(f"{name}: resized from {w} x {h} to {what}")
        return np.concatenate(bands, axis=0)

    # ---- meshes --------------------------------------------------------------------------------

    def meshes(self, obj):
        """The object's geometry as V-Chat meshes, in its own space, split to fit the format's limits."""
        evaluated = obj.evaluated_get(self.depsgraph)
        try:
            me = evaluated.to_mesh()
        except RuntimeError:
            return []
        if me is None or not me.polygons:
            evaluated.to_mesh_clear()
            return []
        n_loops = len(me.loops)
        loop_vert = np.empty(n_loops, np.int64)
        me.loops.foreach_get("vertex_index", loop_vert)
        co = np.empty(len(me.vertices) * 3, np.float64)
        me.vertices.foreach_get("co", co)
        co = co.reshape(-1, 3)
        uv = np.zeros((n_loops, 2), np.float64)
        if me.uv_layers.active:
            buf = np.empty(n_loops * 2, np.float64)
            me.uv_layers.active.uv.foreach_get("vector", buf)
            uv = buf.reshape(-1, 2)
        normals = np.empty(n_loops * 3, np.float64)
        try:
            me.corner_normals.foreach_get("vector", normals)
        except AttributeError:          # before Blender 4.1
            me.calc_normals_split()
            me.loops.foreach_get("normal", normals)
        normals = normals.reshape(-1, 3)
        polys = me.polygons
        starts = np.empty(len(polys), np.int64)
        totals = np.empty(len(polys), np.int64)
        poly_mat = np.empty(len(polys), np.int64)
        polys.foreach_get("loop_start", starts)
        polys.foreach_get("loop_total", totals)
        polys.foreach_get("material_index", poly_mat)
        wrap = np.zeros(len(polys), np.int64)
        part = np.zeros(len(polys), np.int64)
        for attr, target in (("vchat_wrap", wrap), ("vchat_mesh", part)):
            a = me.attributes.get(attr)
            if a is not None and a.domain == "FACE" and len(a.data) == len(polys):
                a.data.foreach_get("value", target)
        me.calc_loop_triangles()
        tris = me.loop_triangles
        tri_loops = np.empty(len(tris) * 3, np.int64)
        tri_poly = np.empty(len(tris), np.int64)
        tris.foreach_get("loops", tri_loops)
        tris.foreach_get("polygon_index", tri_poly)
        tri_loops = tri_loops.reshape(-1, 3)
        by_poly = {}
        for t, p in enumerate(tri_poly.tolist()):
            by_poly.setdefault(p, []).append(t)
        # Faces in V-Chat's order: each polygon kept whole when it is flat and convex, else its triangles.
        # Corners run the other way round, since Direct3D's fronts are clockwise.
        faces = []                      # (polygon index, loop indices)
        for p in range(len(polys)):
            s, t = int(starts[p]), int(totals[p])
            loops = list(range(s, s + t))
            if t == 3 or (self.keep_polygons and t <= MAX_CORNERS and flat_and_convex(co[loop_vert[loops]])):
                faces.append((p, loops[::-1]))
            else:
                faces += [(p, tri_loops[k].tolist()[::-1]) for k in by_poly.get(p, [])]
        frames = obj.vchat.anim_frames if obj.vchat.anim_frames > 1 else 1
        slots = [self.surface(s.material, frames) for s in obj.material_slots] or [self.surface(None, frames)]
        default_quality = QUALITY[obj.vchat.quality]
        stored = [int(q) for q in obj.get("vchat_mesh_quality", [])]
        if stored and min(stored[0], wdb.QUALITY_GOURAUD) != default_quality:
            stored = []                 # the Drawing setting was changed since the import
        out = []
        for which in sorted(set(int(part[p]) for p, _ in faces)):
            chosen = [f for f in faces if int(part[f[0]]) == which]
            quality = stored[which] if 0 <= which < len(stored) else default_quality
            out += self.build(chosen, poly_mat, wrap, loop_vert, co, uv, normals, slots, quality)
        evaluated.to_mesh_clear()
        return out

    def build(self, faces, poly_mat, wrap, loop_vert, co, uv, normals, slots, quality):
        meshes = []

        def start():
            # mesh, vertex map, normal map, surface map, face-data bytes (the closing 0 included)
            return wdb.Mesh(quality=quality, colour_source=wdb.COLOUR_FROM_FACE), {}, {}, {}, 2

        m, vmap, nmap, smap, data_bytes = start()
        for p, loops in faces:
            need_bytes = 2 + 4 * len(loops)
            keys = [(int(loop_vert[l]), round(float(uv[l][0]), 6), round(float(uv[l][1]), 6)) for l in loops]
            keys = [k if k[1] == k[1] and k[2] == k[2] else (k[0], ("nan", l)) for k, l in zip(keys, loops)]
            new_verts = len(set(k for k in keys if k not in vmap))
            slot = int(poly_mat[p]) if 0 <= int(poly_mat[p]) < len(slots) else 0
            if (data_bytes + need_bytes > 0xFFFF or len(m.vertices) + new_verts > 0xFFFF
                    or len(m.normals) + len(loops) > 0xFFFF or (slot not in smap and len(m.surfaces) >= 255)
                    or len(m.faces) >= 0xFFFF):
                meshes.append(m)
                m, vmap, nmap, smap, data_bytes = start()
            face = wdb.Face(vertices=[], normals=[], flags=int(wrap[p]) & (wdb.WRAP_U | wdb.WRAP_V))
            for l, key in zip(loops, keys):
                if key not in vmap:
                    vmap[key] = len(m.vertices)
                    m.vertices.append(space.point(co[key[0]]))
                    m.uvs.append((float(uv[l][0]), float(uv[l][1])))     # exact, not the rounded key
                    m.vertex_colours.append(0xFFFFFFFF)
                face.vertices.append(vmap[key])
                n = space.point(normals[l])
                nkey = tuple(round(float(c), 5) for c in n)
                if nkey not in nmap:
                    nmap[nkey] = len(m.normals)
                    m.normals.append(tuple(float(c) for c in n))
                face.normals.append(nmap[nkey])
            if slot not in smap:
                smap[slot] = len(m.surfaces)
                m.surfaces.append(slots[slot])
            face.surface = smap[slot]
            m.faces.append(face)
            data_bytes += need_bytes
        if m.faces:
            meshes.append(m)
        self.counts["meshes"] += len(meshes)
        self.counts["faces"] += sum(len(x.faces) for x in meshes)
        return meshes

    # ---- frames --------------------------------------------------------------------------------

    def frame_world(self, obj):
        """The object's frame in V-Chat terms (Blender axes), undoing the turn lights and cameras get."""
        return obj.matrix_world @ space.offset(obj).inverted()

    def local(self, obj):
        parent = obj.parent if obj.parent in self.exported else None
        m = self.frame_world(obj)
        return self.frame_world(parent).inverted_safe() @ m if parent else m

    def light(self, obj):
        data = obj.data
        stored = list(data.get("vchat_light", []))
        kind = LIGHT_KIND.get(data.type, wdb.LIGHT_POINT)
        light = wdb.Light(type=kind, colour=_colour(textures.to_srgb(data.color)))
        if len(stored) >= 6:
            if stored[0] == wdb.LIGHT_PARALLEL_POINT and kind == wdb.LIGHT_POINT:
                light.type = wdb.LIGHT_PARALLEL_POINT
            light.constant, light.linear, light.quadratic, light.penumbra, light.umbra = (float(x) for x in stored[1:6])
            if len(stored) >= 7:
                light.padding = (int(stored[6]) & 0xFFFF).to_bytes(2, "little")
        else:
            light.constant, light.linear, light.quadratic = 1.0, 0.0, 0.0
            light.penumbra, light.umbra = 0.5, 0.4
            if data.type == "SPOT":
                light.penumbra = float(data.spot_size) / 2.0
                light.umbra = light.penumbra * (1.0 - float(data.spot_blend))
        return light

    def foldable(self, obj):
        """A light the importer split off a frame's own lights, still in place: it goes back into that frame."""
        return (obj.type == "LIGHT" and obj.get("vchat_attached") and role_of(obj) == "LIGHT"
                and obj.vchat.link == "NONE" and not obj.vchat.spin
                and not any(c in self.exported for c in obj.children)
                and space.is_identity(self.local(obj)))

    def frame(self, obj):
        v = obj.vchat
        f = wdb.Frame(name=self.name_of(obj))
        f.transform = space.matrix_to_d3d(self.local(obj))
        if v.spin:
            f.rotation_axis = (0.0, 1.0, 0.0)
            f.rotation_angle = v.spin * space.SPIN_UNIT
        elif "vchat_rotation" in obj:
            r = list(obj["vchat_rotation"])
            f.rotation_axis, f.rotation_angle = tuple(float(c) for c in r[:3]), float(r[3])
        if "vchat_velocity" in obj:
            f.velocity = tuple(float(c) for c in obj["vchat_velocity"])
        if obj.type in GEOMETRY and role_of(obj) == "NORMAL":
            f.meshes = self.meshes(obj)
        if obj.type == "LIGHT":
            f.lights.append(self.light(obj))
        for child in sorted(obj.children, key=_order):
            if child not in self.exported:
                continue
            if self.foldable(child):
                f.lights.append(self.light(child))
            else:
                f.children.append(self.frame(child))
        self.counts["frames"] += 1
        return f

    # ---- walls and height limits ---------------------------------------------------------------

    def wall_segments(self, obj, role):
        """Wall ends on the ground, as Blender (x, y) pairs, and the heights of the object's corners."""
        evaluated = obj.evaluated_get(self.depsgraph)
        try:
            me = evaluated.to_mesh()
        except RuntimeError:
            return [], []
        if me is None:
            return [], []
        mw = obj.matrix_world
        pts = np.array([tuple(mw @ v.co) for v in me.vertices], np.float64).reshape(-1, 3)
        heights = pts[:, 2].tolist()
        segments = []

        def farthest(indices):
            ground = pts[indices, :2]
            d = ((ground[:, None, :] - ground[None, :, :]) ** 2).sum(axis=2)
            i, j = np.unravel_index(int(d.argmax()), d.shape)     # the first such pair, in corner order
            i, j = min(i, j), max(i, j)
            if d[i, j] > 1e-12:
                segments.append((tuple(ground[i]), tuple(ground[j])))

        if role == "WALLS":
            in_faces = set()
            for poly in me.polygons:
                in_faces.update(poly.edge_keys)
                farthest(list(poly.vertices))
            for e in me.edges:
                if e.key not in in_faces:
                    farthest(list(e.vertices))
        elif len(pts) >= 2:
            if len(pts) > 4000:
                self.notes.append(f"{obj.name}: a wall object with {len(pts)} vertices; a simple plane is enough")
            farthest(list(range(min(len(pts), 4000))))
        evaluated.to_mesh_clear()
        return segments, heights

    def walls_and_limits(self, objects):
        walls, tops, bottoms = [], [], []
        for obj in sorted(objects, key=_order):
            role = role_of(obj)
            if role not in ("WALL", "WALLS", "TOP", "BOTTOM") or obj.type not in GEOMETRY:
                continue
            segments, heights = self.wall_segments(obj, role)
            if role == "TOP" and heights:
                tops.append(min(heights))
            elif role == "BOTTOM" and heights:
                bottoms.append(max(heights))
            else:
                walls += [wdb.Wall(a[0], a[1], b[0], b[1]) for a, b in segments]
        top = min(tops) if tops else float(self.settings.top)
        bottom = max(bottoms) if bottoms else float(self.settings.bottom)
        if top <= bottom:
            self.notes.append(f"the top height limit ({top:g}) is not above the bottom one ({bottom:g})")
        return walls, top, bottom

    # ---- the world ----------------------------------------------------------------------------

    def cameras(self, candidates):
        """Picks one entry and one overview object, names them as V-Chat expects, and drops other cameras."""
        for role, name in CAMERA_NAMES.items():
            chosen = sorted((o for o in candidates if role_of(o) == role), key=_order)
            if chosen:
                keep = chosen[0]
                self.names[keep] = own_name(keep) if own_name(keep).lower() == name else name
                for extra in chosen[1:]:
                    self.exported.discard(extra)
                    self.notes.append(f"{extra.name}: left out, since {keep.name} is already the {name} camera")
        for o in candidates:
            if o.type == "CAMERA" and role_of(o) not in CAMERA_NAMES and o in self.exported:
                self.exported.discard(o)
                self.notes.append(f"{o.name}: left out; only the entry and overview cameras go into a world")

    def run(self):
        objects = [o for o in self.scene.objects if o.type in GEOMETRY | {"EMPTY", "LIGHT", "CAMERA"}]
        self.exported = set(o for o in objects if role_of(o) not in SKIPPED_ROLES)
        self.cameras(list(self.exported))
        root = wdb.Frame()
        roles = {role_of(o) for o in self.exported}
        tops = sorted((o for o in self.exported if o.parent not in self.exported), key=_order)
        for obj in tops:
            f = self.frame(obj)
            if obj.get("vchat_root") and space.is_identity(self.local(obj)):
                root.name, root.meshes, root.lights = f.name, f.meshes, f.lights
                root.children += f.children
            else:
                root.children.append(f)
        if "ENTRY" not in roles:
            self.notes.append("no entry camera: V-Chat will pick where avatars start "
                              "(make a camera and set its V-Chat role to Entry camera)")
        if "OVERVIEW" not in roles:
            self.notes.append("no overview camera (a camera with the role Overview camera)")
        if self.settings.use_ambient:
            stored = list(self.scene.get("vchat_ambient", []))
            ambient = wdb.Light(type=wdb.LIGHT_AMBIENT, colour=_colour(self.settings.ambient), penumbra=0.5, umbra=0.4)
            if len(stored) >= 6:
                ambient.constant, ambient.linear, ambient.quadratic, ambient.penumbra, ambient.umbra = \
                    (float(x) for x in stored[:5])
                ambient.padding = (int(stored[5]) & 0xFFFF).to_bytes(2, "little")
            root.lights.insert(0, ambient)
        walls, top, bottom = self.walls_and_limits(objects)
        self.counts["walls"] = len(walls)
        world = wdb.World(background=_colour(self.settings.background), walls=walls, top=top, bottom=bottom,
                          root=root)
        self.notes += world.problems()
        self.write(world)
        return self

    def write(self, world):
        data = os.path.join(self.folder, "Data")
        images = os.path.join(self.folder, "Images")
        os.makedirs(data, exist_ok=True)
        world.save(os.path.join(data, "world.wdb"))
        colours = {}
        if self.images:
            os.makedirs(images, exist_ok=True)
        for image, name in self.images.items():
            try:
                rgba = textures.from_blender(image)
            except Exception as error:
                self.notes.append(f"{image.name}: could not read its pixels ({error})")
                continue
            rgba = self.prepare_texture(image, name, rgba)
            textures.count_colours(rgba, colours)
            indexed = textures.quantize(rgba)
            path = os.path.join(images, name)
            if name.lower().endswith(".gif"):
                gif.save(indexed, path)
            else:
                png8.save(indexed, path)
            self.counts["textures"] += 1
        links = []
        try:
            unattached = [(int(order), hotlinks.parse_line(line))
                          for order, line in json.loads(self.scene.get("vchat_unattached_links", "[]"))]
        except Exception:
            unattached = []
        for obj in sorted(self.exported, key=lambda o: (o.get("vchat_link_order", 1 << 30), self.name_of(o))):
            v = obj.vchat
            if v.link == "NONE":
                continue
            link = hotlinks.Hotlink(object=self.name_of(obj), description=v.description)
            if v.link == "URL":
                link.kind, link.address = hotlinks.WEB_LINK, v.address
            else:
                link.kind = hotlinks.PORTAL
                link.server, link.channel = v.server, v.channel
                link.channel_bytes = bytes.fromhex(obj.get("vchat_channel_bytes", ""))
                link.editable, link.walk_in, link.enabled, link.reach = v.editable, v.walk_in, v.enabled, v.reach
                if v.use_destination:
                    link.destination = tuple(v.destination) + tuple(v.destination_dir)
            try:
                hotlinks.parse_line(hotlinks.format_line(link))
                links.append((obj, link))
            except Exception as error:      # one bad line would make V-Chat drop every hotlink
                self.notes.append(f"{obj.name}: hotlink left out ({error})")
        ordered = [(o.get("vchat_link_order", 1 << 30), i, link) for i, (o, link) in enumerate(links)]
        # Hotlinks the imported world had for objects it lacks go back where they were.
        ordered += [(order, -1, link) for order, link in unattached]
        links = [link for _, _, link in sorted(ordered, key=lambda t: (t[0], t[1]))]
        if links:
            hotlinks.save(links, os.path.join(data, "hotlinks.txt"))
        self.counts["links"] = len(links)
        about = self.settings.about
        if about is not None and about.as_string().strip():
            with open(os.path.join(data, "about.txt"), "wb") as f:
                f.write(letters.write(about.as_string().replace("\n", "\r\n")))
        palette_written = False
        source = bpy.path.abspath(self.settings.palette_file) if self.settings.palette_file else ""
        if source and os.path.isfile(source):
            with open(source, "rb") as f:
                raw = f.read()
            problem = vpalette.client_problem(raw)
            if problem is None:
                with open(os.path.join(data, "world.pal"), "wb") as f:
                    f.write(raw)
                palette_written = True
            else:
                self.notes.append(f"{source}: not used as the palette ({problem})")
        if not palette_written:
            colours = textures.world_palette(colours, quantize.plain_colours(world))
            vpalette.Palette(colours).save(os.path.join(data, "world.pal"))
        sounds = bpy.path.abspath(self.settings.sounds_folder) if self.settings.sounds_folder else ""
        if sounds and os.path.isdir(sounds):
            out = os.path.join(self.folder, "Sounds")
            if os.path.abspath(out) != os.path.abspath(sounds):
                os.makedirs(out, exist_ok=True)
                for entry in os.listdir(sounds):
                    src = os.path.join(sounds, entry)
                    if os.path.isfile(src):
                        shutil.copy2(src, os.path.join(out, entry))


def export_world(context, folder, keep_polygons=True):
    return WorldExporter(context, folder, keep_polygons).run()
