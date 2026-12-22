"""Reads a V-Chat world (world.wdb and its folder) into the Blender scene."""
import json
import os
import re

import bpy
import numpy as np

from . import space, textures
from .vchatfmt import hotlinks, letters, palette as vpalette, wdb

ANIM = re.compile(r"^anim(\d\d)(\d\d)", re.IGNORECASE)
SPIN = re.compile(r"^spin(\d{4})", re.IGNORECASE)

LIGHT_TYPES = {wdb.LIGHT_POINT: "POINT", wdb.LIGHT_SPOT: "SPOT", wdb.LIGHT_DIRECTIONAL: "SUN",
               wdb.LIGHT_PARALLEL_POINT: "POINT"}


def _rgb(colour):
    return ((colour >> 16) & 255) / 255.0, ((colour >> 8) & 255) / 255.0, (colour & 255) / 255.0


class WorldImporter:
    def __init__(self, context, path, use_lights=True):
        self.context = context
        self.path = path
        self.use_lights = use_lights
        data = os.path.dirname(os.path.abspath(path))
        self.world_dir = os.path.dirname(data) if os.path.basename(data).lower() == "data" else data
        self.data_dir = data
        shared = os.path.join(os.path.dirname(os.path.dirname(self.world_dir)), "Shared", "Images")
        self.image_dirs = [os.path.join(self.world_dir, "Images"), shared, data]
        self.images = {}
        self.materials = {}
        self.objects_by_name = {}
        self.unattached = []
        self.notes = []
        self.counts = {"objects": 0, "faces": 0, "textures": 0, "missing": 0}

    # ---- textures and materials ---------------------------------------------------------------

    def image(self, name):
        key = name.lower()
        if key in self.images:
            return self.images[key]
        image = None
        path = textures.find(name, self.image_dirs)
        if path:
            rgba = textures.read_file(path)
            if rgba is None:
                try:
                    image = bpy.data.images.load(path, check_existing=True)
                    rgba = textures.key_green(textures.from_blender(image))
                    bpy.data.images.remove(image)
                except RuntimeError:
                    rgba = None
            if rgba is not None:
                image = textures.to_blender(name, rgba)
                image["vchat_texture"] = os.path.basename(path)
                self.counts["textures"] += 1
        if image is None:
            self.counts["missing"] += 1
            self.notes.append(f"texture {name} was not found")
        self.images[key] = image
        return image

    def material(self, surface, lit, anim_frames):
        key = (surface.texture.lower(), surface.colour, surface.material_flag, float(surface.material_unused),
               float(surface.specular_power), lit, anim_frames)
        if key in self.materials:
            return self.materials[key]
        name = os.path.splitext(surface.texture)[0] if surface.texture else "colour %06X" % (surface.colour & 0xFFFFFF)
        mat = bpy.data.materials.new(name)
        # Blender keeps whole numbers in 32 signed bits; the exporter masks them back to the colour.
        mat["vchat_colour"] = surface.colour - (1 << 32) if surface.colour >= 1 << 31 else surface.colour
        if surface.texture:
            mat["vchat_texture"] = surface.texture
        mat["vchat_material"] = [surface.material_flag, float(surface.material_unused), float(surface.specular_power)]
        r, g, b = textures.to_linear(_rgb(surface.colour))
        mat.diffuse_color = (r, g, b, 1.0)
        try:
            mat.use_nodes = True
        except AttributeError:
            pass
        nodes, links = mat.node_tree.nodes, mat.node_tree.links
        nodes.clear()
        out = nodes.new("ShaderNodeOutputMaterial")
        out.location = (600, 0)
        if lit:
            shader = nodes.new("ShaderNodeBsdfPrincipled")
            colour_in = shader.inputs["Base Color"]
        else:
            shader = nodes.new("ShaderNodeEmission")
            colour_in = shader.inputs["Color"]
        shader.location = (200, 0)
        image = self.image(surface.texture) if surface.texture else None
        if image is not None:
            tex = nodes.new("ShaderNodeTexImage")
            tex.image = image
            tex.location = (-400, 0)
            if anim_frames > 1:
                uv = nodes.new("ShaderNodeUVMap")
                uv.location = (-800, 0)
                mapping = nodes.new("ShaderNodeMapping")
                mapping.location = (-600, 0)
                mapping.inputs["Scale"].default_value[1] = 1.0 / anim_frames
                mapping.inputs["Location"].default_value[1] = 1.0 - 1.0 / anim_frames
                links.new(uv.outputs["UV"], mapping.inputs["Vector"])
                links.new(mapping.outputs["Vector"], tex.inputs["Vector"])
            source = tex.outputs["Color"]
            if surface.colour & 0xFFFFFF != 0xFFFFFF:
                mix = nodes.new("ShaderNodeMix")
                mix.data_type = "RGBA"
                mix.blend_type = "MULTIPLY"
                mix.inputs["Factor"].default_value = 1.0
                mix.inputs[7].default_value = (r, g, b, 1.0)
                links.new(source, mix.inputs[6])
                source = mix.outputs[2]
                mix.location = (-100, 0)
            links.new(source, colour_in)
            transparent = nodes.new("ShaderNodeBsdfTransparent")
            transparent.location = (200, -200)
            blend = nodes.new("ShaderNodeMixShader")
            blend.location = (400, 0)
            links.new(tex.outputs["Alpha"], blend.inputs["Fac"])
            links.new(transparent.outputs[0], blend.inputs[1])
            links.new(shader.outputs[0], blend.inputs[2])
            links.new(blend.outputs[0], out.inputs["Surface"])
        else:
            colour_in.default_value = (r, g, b, 1.0)
            links.new(shader.outputs[0], out.inputs["Surface"])
        for attr, value in (("surface_render_method", "DITHERED"), ("blend_method", "CLIP")):
            try:
                setattr(mat, attr, value)
                break
            except (AttributeError, TypeError):
                continue
        self.materials[key] = mat
        return mat

    # ---- frames ------------------------------------------------------------------------------

    def link(self, obj, parent, local, order):
        """Puts obj in the scene under parent, where local is its frame's Direct3D transform as a Blender matrix."""
        obj["vchat_imported"] = True          # an empty V-Chat name stays empty on export
        obj["vchat_order"] = order            # its place among its parent's frames, kept on export
        self.collection.objects.link(obj)
        obj.parent = parent
        basis, rest = space.split_shear(space.offset(parent).inverted() @ local @ space.offset(obj))
        if parent is None and space.has_shear(rest):
            self.notes.append(f"{obj.name}: its frame is sheared, which Blender cannot show without a parent")
        obj.matrix_parent_inverse = rest if parent is not None else space.IDENTITY.copy()
        obj.matrix_basis = basis
        self.counts["objects"] += 1
        self.objects_by_name.setdefault(obj.vchat.name.lower(), obj)

    @staticmethod
    def copy_vertex(verts, v):
        verts.append(verts[v])
        return len(verts) - 1

    def mesh(self, frame, anim_frames):
        verts, faces, slots, uvs, normals, wraps, which = [], [], [], [], [], [], []
        mats, used = [], set()
        has_normals = all(m.normals for m in frame.meshes)
        for mi, m in enumerate(frame.meshes):
            base = len(verts)
            lit = m.quality >= wdb.QUALITY_FLAT
            verts += [space.point(v) for v in m.vertices]
            surface_slot = []
            for s in m.surfaces:
                mat = self.material(s, lit, anim_frames)
                if mat not in mats:
                    mats.append(mat)
                surface_slot.append(mats.index(mat))
            for f in m.faces:
                corners = list(reversed(range(len(f.vertices))))
                # Corners repeated next to each other add nothing; a face left with under three is a line.
                corners = [c for i, c in enumerate(corners) if f.vertices[c] != f.vertices[corners[i - 1]]]
                if len(corners) < 3:
                    self.notes.append(f"{frame.name}: left out a face with fewer than three distinct corners")
                    continue
                face = [base + f.vertices[c] for c in corners]
                face = [v if v not in face[:i] else self.copy_vertex(verts, v) for i, v in enumerate(face)]
                key = frozenset(face)
                if key in used:
                    # Blender keeps one face per set of vertices, so a second face on the same corners
                    # (often the back of a two-sided wall) gets corners of its own.
                    face = [self.copy_vertex(verts, v) for v in face]
                used.add(frozenset(face))
                faces.append(face)
                for c in corners:
                    u, t = m.uvs[f.vertices[c]]
                    uvs += (u, t)        # V-Chat's v also runs up from the image's bottom
                if has_normals:
                    for c in corners:
                        normals.append(space.point(m.normals[f.normals[c]]))
                slots.append(surface_slot[f.surface] if f.surface < len(surface_slot) else 0)
                wraps.append(f.flags)
                which.append(mi)
        me = bpy.data.meshes.new(frame.name or "mesh")
        me.from_pydata(verts, [], faces)
        for mat in mats:
            me.materials.append(mat)
        if faces:
            me.polygons.foreach_set("material_index", slots)
            layer = me.uv_layers.new(name="UVMap")
            layer.uv.foreach_set("vector", uvs)
            wrap = me.attributes.new("vchat_wrap", "INT", "FACE")
            wrap.data.foreach_set("value", wraps)
            if len(frame.meshes) > 1:
                part = me.attributes.new("vchat_mesh", "INT", "FACE")
                part.data.foreach_set("value", which)
        me.validate(clean_customdata=False)
        if has_normals and faces and len(normals) == len(me.loops):
            try:
                me.normals_split_custom_set(normals)
            except (RuntimeError, TypeError):
                pass
        me.update()
        self.counts["faces"] += len(me.polygons)
        return me

    def frame(self, frame, parent, order):
        name = frame.name
        low = name.lower()
        local = space.matrix_from_d3d(frame.transform)
        lights = []
        for light in frame.lights:
            if light.type == wdb.LIGHT_AMBIENT:
                self.ambient(light)
            elif self.use_lights:
                lights.append(light)
        anim = ANIM.match(name)
        anim_frames = int(anim.group(1)) if anim else 0
        if low in ("avatar", "camera1"):
            obj = bpy.data.objects.new(name, bpy.data.cameras.new(name))
            obj.vchat.role = "ENTRY" if low == "avatar" else "OVERVIEW"
        elif frame.meshes:
            obj = bpy.data.objects.new(name or "frame", self.mesh(frame, anim_frames))
            obj.vchat.quality = {0: "WIRE", 1: "UNLIT", 2: "FLAT"}.get(frame.meshes[0].quality, "GOURAUD")
            if len(frame.meshes) > 1 or frame.meshes[0].quality > wdb.QUALITY_GOURAUD:
                obj["vchat_mesh_quality"] = [m.quality for m in frame.meshes]
        elif len(lights) == 1:                # a frame that only holds a light becomes that light
            obj = bpy.data.objects.new(name or "light", self.light_data(lights.pop(), name or "light"))
            obj.vchat.role = "LIGHT"
        else:
            obj = bpy.data.objects.new(name or "frame", None)
            obj.empty_display_type = "PLAIN_AXES"
            obj.empty_display_size = 0.5
        if low.startswith("_cd"):
            # V-Chat Author keeps its collision objects as empty frames; the walls are in the walls list.
            obj.vchat.role = "NORMAL"
        obj.vchat.name = name
        if anim_frames:
            obj.vchat.anim_frames = anim_frames
            obj.vchat.anim_period = int(anim.group(2))
        if frame.rotation_angle:
            axis = tuple(round(float(c), 6) for c in frame.rotation_axis)
            angle = float(frame.rotation_angle)
            spin = space.spin_from_angle(angle)
            if axis == (0.0, 1.0, 0.0) and 0 < spin <= 3599 and abs(spin * space.SPIN_UNIT - angle) < 1e-6:
                obj.vchat.spin = spin
            else:
                obj["vchat_rotation"] = [float(c) for c in frame.rotation_axis] + [float(frame.rotation_angle)]
        if any(frame.velocity):
            obj["vchat_velocity"] = [float(c) for c in frame.velocity]
        self.link(obj, parent, local, order)
        for i, light in enumerate(lights):
            self.attached_light(light, obj, i)
        for i, child in enumerate(frame.children):
            self.frame(child, obj, i)
        return obj

    def ambient(self, light):
        settings = self.context.scene.vchat
        settings.use_ambient = True
        settings.ambient = _rgb(light.colour)
        self.context.scene["vchat_ambient"] = [float(light.constant), float(light.linear), float(light.quadratic),
                                               float(light.penumbra), float(light.umbra),
                                               int.from_bytes(light.padding, "little")]

    def light_data(self, light, name):
        kind = LIGHT_TYPES.get(light.type, "POINT")
        data = bpy.data.lights.new(name, kind)
        data.color = textures.to_linear(_rgb(light.colour))
        data.energy = 3.0 if kind == "SUN" else 200.0
        if kind == "SPOT":
            data.spot_size = min(3.14159, max(0.01, float(light.penumbra) * 2.0))
            data.spot_blend = 0.15
        data["vchat_light"] = [light.type, float(light.constant), float(light.linear), float(light.quadratic),
                               float(light.penumbra), float(light.umbra), int.from_bytes(light.padding, "little")]
        return data

    def attached_light(self, light, parent, index):
        """A light that shares its frame with geometry or other lights: a child object, folded back on export."""
        obj = bpy.data.objects.new(f"{parent.name} light {index + 1}", self.light_data(light, f"{parent.name} light"))
        obj.vchat.role = "LIGHT"
        obj["vchat_attached"] = True
        obj["vchat_order"] = index
        self.collection.objects.link(obj)
        obj.parent = parent
        obj.matrix_parent_inverse.identity()
        obj.matrix_basis = space.offset(parent).inverted() @ space.LOOK
        self.counts["objects"] += 1

    # ---- the world ----------------------------------------------------------------------------

    def walls(self, world):
        if not world.walls:
            return
        lo, hi = float(world.bottom), float(world.top)
        if hi <= lo:
            hi = lo + 2.0
        verts, faces = [], []
        for w in world.walls:
            k = len(verts)
            verts += [(w.x1, w.z1, lo), (w.x2, w.z2, lo), (w.x2, w.z2, hi), (w.x1, w.z1, hi)]
            faces.append((k, k + 1, k + 2, k + 3))
        me = bpy.data.meshes.new("V-Chat walls")
        me.from_pydata(verts, [], faces)
        me.update()
        obj = bpy.data.objects.new("V-Chat walls", me)
        obj.vchat.role = "WALLS"
        obj.display_type = "WIRE"
        obj.hide_render = True
        self.collection.objects.link(obj)

    def run(self):
        world = wdb.load(self.path)
        scene = self.context.scene
        name = os.path.basename(self.world_dir.rstrip("\\/")) or "V-Chat world"
        self.collection = bpy.data.collections.new(name)
        scene.collection.children.link(self.collection)
        s = scene.vchat
        s.background = _rgb(world.background)
        s.top = float(world.top)
        s.bottom = float(world.bottom)
        s.use_ambient = False
        for key in ("vchat_ambient", "vchat_unattached_links"):
            if key in scene:
                del scene[key]
        root = world.root
        for light in root.lights:
            if light.type == wdb.LIGHT_AMBIENT:
                self.ambient(light)
        others = [l for l in root.lights if l.type != wdb.LIGHT_AMBIENT]
        holder = None
        identity = all(abs(a - b) < 1e-6 for a, b in zip(root.transform, wdb.IDENTITY))
        sheared = any(space.has_shear(space.matrix_from_d3d(c.transform)) for c in root.children)
        if root.meshes or (others and self.use_lights) or not identity or sheared:
            # Only then does the root need an object of its own (a sheared frame needs a parent to hold
            # its shear); the exporter folds it back into the root.
            holder = self.frame(wdb.Frame(name=root.name, transform=root.transform, meshes=root.meshes,
                                          lights=others), None, 0)
            holder.name = "V-Chat root"
            holder["vchat_root"] = True
        for i, child in enumerate(root.children):
            self.frame(child, holder, i)
        self.walls(world)
        about = os.path.join(self.data_dir, "about.txt")
        if os.path.isfile(about):
            text = bpy.data.texts.new("about.txt")
            with open(about, "rb") as f:
                text.write(letters.read(f.read()).replace("\r\n", "\n"))
            s.about = text
        pal = os.path.join(self.data_dir, "world.pal")
        if os.path.isfile(pal):
            with open(pal, "rb") as f:
                if vpalette.client_problem(f.read()) is None:
                    s.palette_file = pal
        sounds = os.path.join(self.world_dir, "Sounds")
        if os.path.isdir(sounds):
            s.sounds_folder = sounds
        links = os.path.join(self.data_dir, "hotlinks.txt")
        if os.path.isfile(links):
            try:
                for i, link in enumerate(hotlinks.load(links)):
                    self.apply_link(link, i)
                if self.unattached:
                    scene["vchat_unattached_links"] = json.dumps(self.unattached)
            except Exception as error:      # the client would drop the whole file too
                self.notes.append(f"hotlinks.txt: {error}")
        return self

    def apply_link(self, link, order):
        obj = self.objects_by_name.get(link.object.lower())
        if obj is None:
            # V-Chat ignores it, but the world keeps it; so does the scene, for the export.
            self.notes.append(f"hotlink for {link.object}: no such object")
            self.unattached.append([order, hotlinks.format_line(link)])
            return
        obj["vchat_link_order"] = order
        v = obj.vchat
        v.link = "URL" if link.kind == hotlinks.WEB_LINK else "PORTAL"
        v.address, v.server, v.channel, v.description = link.address, link.server, link.channel, link.description
        if link.spelled_channel() != link.channel.encode("utf-8"):     # in an old alphabet, and an address
            obj["vchat_channel_bytes"] = link.channel_bytes.hex()
        v.editable, v.walk_in, v.enabled, v.reach = link.editable, link.walk_in, link.enabled, link.reach
        if link.destination:
            v.use_destination = True
            v.destination = link.destination[:3]
            v.destination_dir = link.destination[3:]


def import_world(context, path, use_lights=True):
    return WorldImporter(context, path, use_lights).run()
