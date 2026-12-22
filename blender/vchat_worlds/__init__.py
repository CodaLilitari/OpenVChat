# V-Chat worlds for Blender: import and export Microsoft V-Chat 2.0 worlds.
# Part of OpenVChat (Apache-2.0 with the OpenVChat AI Attribution Addendum).
"""Imports V-Chat 2.0 worlds (world.wdb) into Blender and exports scenes as V-Chat world folders."""

bl_info = {
    "name": "V-Chat worlds",
    "author": "OpenVChat",
    "version": (0, 3, 0),
    "blender": (4, 2, 0),
    "location": "File > Import / Export > V-Chat world; Properties > Object and Scene > V-Chat",
    "description": "Import and export Microsoft V-Chat 2.0 worlds",
    "category": "Import-Export",
}

import os

import bpy
from bpy.props import (BoolProperty, EnumProperty, FloatProperty, FloatVectorProperty, IntProperty,
                       PointerProperty, StringProperty)
from bpy_extras.io_utils import ImportHelper

ROLES = [
    ("AUTO", "From name", "Decide from the object's type and name, as V-Chat Author does (_CD, _CDYMAX, _CDYMIN, avatar, camera1)"),
    ("NORMAL", "Ordinary", "Geometry, an empty or a light that goes into the world as it is"),
    ("ENTRY", "Entry camera", "Where avatars appear and which way they face (written as the frame avatar). "
              "For an object other than a camera, its +Y axis is the way they face"),
    ("OVERVIEW", "Overview camera", "The overview view (written as the frame camera1)"),
    ("WALL", "Wall", "One collision wall, taken from the object's longest edge on the ground"),
    ("WALLS", "Walls", "Collision walls, one per edge on the ground"),
    ("TOP", "Height limit: top", "Avatars cannot rise above this object's lowest point"),
    ("BOTTOM", "Height limit: bottom", "Avatars cannot sink below this object's highest point"),
    ("LIGHT", "Light", "A light"),
    ("IGNORE", "Leave out", "Not exported"),
]


class VChatObject(bpy.types.PropertyGroup):
    role: EnumProperty(name="Role", items=ROLES, default="AUTO")
    name: StringProperty(name="V-Chat name", description="The frame name written to the world. Empty: the object's name")
    quality: EnumProperty(name="Drawing", default="UNLIT", items=[
        ("UNLIT", "Unlit", "Solid, at the texture's own brightness (most V-Chat worlds)"),
        ("FLAT", "Flat lit", "Solid, flat-shaded and lit"),
        ("GOURAUD", "Smooth lit", "Solid, Gouraud-shaded and lit"),
        ("WIRE", "Wireframe", "Lines only"),
    ])
    spin: IntProperty(name="Spin", description="Turn about the object's up axis, in tenths of a degree per update (SPINxxxx)",
                      min=0, max=3599, default=0)
    anim_frames: IntProperty(name="Frames", description="Animated texture: how many frames are stacked top to bottom (ANIMffpp)",
                             min=0, max=99, default=0)
    anim_period: IntProperty(name="Hundredths per frame", description="How long each frame shows, in hundredths of a second",
                             min=1, max=99, default=10)
    link: EnumProperty(name="Hotlink", default="NONE", items=[
        ("NONE", "None", "No hotlink"),
        ("URL", "Web link", "Clicking opens a web page"),
        ("PORTAL", "Portal", "Clicking takes the user to another V-Chat channel"),
    ])
    address: StringProperty(name="Address", description="The web page to open")
    server: StringProperty(name="Server", description="The IRC server the portal leads to")
    channel: StringProperty(name="Channel", description="The channel the portal leads to, such as #V-ChatLobby")
    description: StringProperty(name="Description", description="Shown in the status bar when the pointer is over the object")
    editable: BoolProperty(name="Owner may edit", description="In a homespace, the owner may change this portal")
    walk_in: BoolProperty(name="Walk in", description="Walking into the object uses the portal (the object is named portal + digits)")
    enabled: BoolProperty(name="Enabled", default=True)
    reach: FloatProperty(name="Reach", description="How far away a click still works, in world units", default=10000.0, min=0.0)
    use_destination: BoolProperty(name="Arrival point", description="Set where the user arrives in the other world")
    destination: FloatVectorProperty(name="Arrive at", size=3, description="Position, in V-Chat's own coordinates")
    destination_dir: FloatVectorProperty(name="Facing", size=3, description="Direction, in V-Chat's own coordinates")


class VChatWorld(bpy.types.PropertyGroup):
    background: FloatVectorProperty(name="Background", subtype="COLOR_GAMMA", size=3, min=0.0, max=1.0, default=(0.0, 0.0, 0.0))
    top: FloatProperty(name="Top", description="The highest an avatar may go, unless a Top limit object says otherwise", default=10.0)
    bottom: FloatProperty(name="Bottom", description="The lowest an avatar may go, unless a Bottom limit object says otherwise", default=0.0)
    use_ambient: BoolProperty(name="Ambient light", default=False)
    ambient: FloatVectorProperty(name="Ambient colour", subtype="COLOR_GAMMA", size=3, min=0.0, max=1.0, default=(0.5, 0.5, 0.5))
    about: PointerProperty(name="About text", type=bpy.types.Text, description="Text for V-Chat's about-this-world box (about.txt)")
    sounds_folder: StringProperty(name="Sounds", subtype="DIR_PATH", description="A folder whose files are copied into the world's Sounds folder (sound.htm and its sounds)")
    palette_file: StringProperty(name="Palette", subtype="FILE_PATH", description="A world.pal to copy. Empty: one is made from the textures")
    texture_format: EnumProperty(name="Textures", default="GIF", items=[
        ("GIF", "GIF", "As every shipped V-Chat world has them"),
        ("PNG", "PNG", "8-bit palette PNG, which V-Chat 2.0's loader also reads"),
    ])
    texture_size: EnumProperty(name="Largest side", default="256",
                               description="Textures, or each frame of an animated one, are scaled to powers of two "
                                           "no larger than this. Textures that came in with a V-Chat world keep their size",
                               items=[
        ("128", "128", ""), ("256", "256", "The V-Chat SDK asks for 256 x 256 or smaller where possible"),
        ("512", "512", "The largest V-Chat takes without scaling it down itself"),
    ])


class IMPORT_SCENE_OT_vchat_world(bpy.types.Operator, ImportHelper):
    """Import a V-Chat 2.0 world (world.wdb), with its textures, walls, cameras and hotlinks"""
    bl_idname = "import_scene.vchat_world"
    bl_label = "Import V-Chat world"
    bl_options = {"REGISTER", "UNDO"}
    filename_ext = ".wdb"
    filter_glob: StringProperty(default="*.wdb", options={"HIDDEN"})
    use_lights: BoolProperty(name="Lights", description="Import the world's lights", default=True)

    def invoke(self, context, event):
        if not self.filepath:
            orig = _get_originals_module()
            root = None
            prefs = context.preferences.addons.get(__package__)
            if prefs and getattr(prefs.preferences, "vchat_root", "").strip():
                root = bpy.path.abspath(prefs.preferences.vchat_root.strip())
            elif orig is not None:
                root = orig.get_configured_root(auto_detect=True)
            if root and os.path.isdir(root):
                for sub in ("NewWorlds", "Worlds"):
                    cand = os.path.join(root, sub)
                    if os.path.isdir(cand):
                        root = cand
                        break
                self.filepath = os.path.join(root, "")
        return super().invoke(context, event)

    def execute(self, context):
        from . import importer
        try:
            result = importer.import_world(context, self.filepath, self.use_lights)
        except Exception as error:
            self.report({"ERROR"}, f"Could not import the world: {error}")
            return {"CANCELLED"}
        c = result.counts
        for note in result.notes:
            print("V-Chat import:", note)
        self.report({"INFO"}, f"Imported {c['objects']} objects, {c['faces']} faces and {c['textures']} textures"
                    + (f"; {c['missing']} textures missing" if c["missing"] else ""))
        return {"FINISHED"}


class EXPORT_SCENE_OT_vchat_world(bpy.types.Operator):
    """Export the scene as a V-Chat 2.0 world folder (Data, Images, Sounds)"""
    bl_idname = "export_scene.vchat_world"
    bl_label = "Export V-Chat world"
    bl_options = {"REGISTER"}
    directory: StringProperty(subtype="DIR_PATH")
    filter_folder: BoolProperty(default=True, options={"HIDDEN"})
    keep_polygons: BoolProperty(name="Keep flat polygons",
                                description="Write flat, convex polygons whole, as V-Chat worlds have them; "
                                            "off splits everything into triangles", default=True)

    def invoke(self, context, event):
        context.window_manager.fileselect_add(self)
        return {"RUNNING_MODAL"}

    def execute(self, context):
        from . import exporter
        if not self.directory:
            self.report({"ERROR"}, "Choose the world's folder")
            return {"CANCELLED"}
        try:
            result = exporter.export_world(context, self.directory, self.keep_polygons)
        except Exception as error:
            self.report({"ERROR"}, f"Could not export the world: {error}")
            return {"CANCELLED"}
        c = result.counts
        for note in result.notes:
            print("V-Chat export:", note)
        self.report({"INFO"}, f"Exported {c['frames']} frames, {c['faces']} faces, {c['textures']} textures, "
                    f"{c['walls']} walls and {c['links']} hotlinks" + (f"; {len(result.notes)} notes in the console" if result.notes else ""))
        return {"FINISHED"}


class OBJECT_PT_vchat(bpy.types.Panel):
    bl_label = "V-Chat"
    bl_space_type = "PROPERTIES"
    bl_region_type = "WINDOW"
    bl_context = "object"

    def draw(self, context):
        v = context.object.vchat
        layout = self.layout
        layout.use_property_split = True
        layout.prop(v, "role")
        layout.prop(v, "name")
        if context.object.type in {"MESH", "CURVE", "SURFACE", "META", "FONT"}:
            layout.prop(v, "quality")
        layout.prop(v, "spin")
        col = layout.column(heading="Animated texture")
        col.prop(v, "anim_frames")
        if v.anim_frames:
            col.prop(v, "anim_period")
        layout.prop(v, "link")
        if v.link == "URL":
            layout.prop(v, "address")
            layout.prop(v, "description")
        elif v.link == "PORTAL":
            for name in ("server", "channel", "description", "enabled", "walk_in", "editable", "reach", "use_destination"):
                layout.prop(v, name)
            if v.use_destination:
                layout.prop(v, "destination")
                layout.prop(v, "destination_dir")


class SCENE_PT_vchat(bpy.types.Panel):
    bl_label = "V-Chat world"
    bl_space_type = "PROPERTIES"
    bl_region_type = "WINDOW"
    bl_context = "scene"

    def draw(self, context):
        s = context.scene.vchat
        layout = self.layout
        layout.use_property_split = True
        layout.prop(s, "background")
        col = layout.column(heading="Height limits")
        col.prop(s, "top")
        col.prop(s, "bottom")
        layout.prop(s, "use_ambient")
        if s.use_ambient:
            layout.prop(s, "ambient")
        layout.prop(s, "about")
        layout.prop(s, "sounds_folder")
        layout.prop(s, "palette_file")
        layout.prop(s, "texture_format")
        layout.prop(s, "texture_size")
        layout.operator(EXPORT_SCENE_OT_vchat_world.bl_idname, icon="EXPORT")


def _get_originals_module():
    try:
        from .vchatfmt import originals
        return originals
    except ImportError:
        try:
            from vchatfmt import originals
            return originals
        except ImportError:
            return None


class VCHAT_OT_detect_originals(bpy.types.Operator):
    """Auto-detect an installed Microsoft V-Chat 2.0 folder and save it to shared OpenVChat config"""
    bl_idname = "vchat_worlds.detect_originals"
    bl_label = "Auto-Detect V-Chat 2.0"

    def execute(self, context):
        orig = _get_originals_module()
        if orig is None:
            self.report({"ERROR"}, "vchatfmt.originals module is unavailable")
            return {"CANCELLED"}
        found = orig.detect_existing_installs()
        if not found:
            self.report({"WARNING"}, "No existing Microsoft V-Chat 2.0 installation found. Use Import Archive instead.")
            return {"CANCELLED"}
        res = orig.import_from_source(found[0], save_config=True)
        prefs = context.preferences.addons.get(__package__)
        if prefs:
            prefs.preferences.vchat_root = res.vchat_root
        self.report(
            {"INFO"},
            f"Linked {res.vchat_root} ({len(res.report.worlds)} worlds, {res.report.verified_binary_count}/8 verified binaries)",
        )
        return {"FINISHED"}


class VCHAT_OT_import_originals(bpy.types.Operator, ImportHelper):
    """Import V-Chat worlds, avatars, art, and binaries from a downloaded archive (.zip, .exe, .cab)"""
    bl_idname = "vchat_worlds.import_originals"
    bl_label = "Import Downloaded V-Chat Archive..."
    filter_glob: StringProperty(default="*.zip;*.exe;*.cab", options={"HIDDEN"})

    def execute(self, context):
        orig = _get_originals_module()
        if orig is None:
            self.report({"ERROR"}, "vchatfmt.originals module is unavailable")
            return {"CANCELLED"}
        try:
            res = orig.import_from_source(self.filepath, save_config=True)
        except Exception as error:
            self.report({"ERROR"}, str(error))
            return {"CANCELLED"}
        prefs = context.preferences.addons.get(__package__)
        if prefs:
            prefs.preferences.vchat_root = res.vchat_root
        self.report(
            {"INFO"},
            f"Imported to {res.vchat_root}: {len(res.report.worlds)} worlds, "
            f"{res.report.avatar_count} avatars, {res.report.verified_binary_count}/8 verified binaries",
        )
        return {"FINISHED"}


class VCHAT_OT_save_originals_config(bpy.types.Operator):
    """Save the V-Chat folder path to shared OpenVChat config (openvchat.ini)"""
    bl_idname = "vchat_worlds.save_originals_config"
    bl_label = "Save Shared Config"

    def execute(self, context):
        orig = _get_originals_module()
        prefs = context.preferences.addons.get(__package__)
        if orig is None or not prefs:
            return {"CANCELLED"}
        folder = bpy.path.abspath(prefs.preferences.vchat_root.strip())
        if not folder or not os.path.isdir(folder):
            self.report({"ERROR"}, "Choose an existing V-Chat folder first")
            return {"CANCELLED"}
        saved = orig.save_configured_paths(folder)
        self.report({"INFO"}, f"Saved shared OpenVChat config to {saved}")
        return {"FINISHED"}


class VChatWorldsPreferences(bpy.types.AddonPreferences):
    bl_idname = __package__

    vchat_root: StringProperty(
        name="V-Chat 2.0 Folder",
        subtype="DIR_PATH",
        description="Shared V-Chat 2.0 worlds, avatars, art, and binaries folder (synced with openvchat.ini)",
        default="",
    )

    def draw(self, context):
        layout = self.layout
        orig = _get_originals_module()
        if not self.vchat_root and orig is not None:
            detected = orig.get_configured_root(auto_detect=True)
            if detected:
                self.vchat_root = detected

        layout.label(text="V-Chat 2.0 Files (shared with openvchat-client, vchatfmt, and MCP tools)")
        layout.prop(self, "vchat_root")
        row = layout.row(align=True)
        row.operator(VCHAT_OT_detect_originals.bl_idname, icon="VIEWZOOM")
        row.operator(VCHAT_OT_import_originals.bl_idname, icon="IMPORT")
        row.operator(VCHAT_OT_save_originals_config.bl_idname, icon="FILE_TICK")

        if orig is not None:
            box = layout.box()
            box.label(text="Download original V-Chat 2.0 files externally (opens in browser):")
            url_row = box.row(align=True)
            for src in orig.DOWNLOAD_SOURCES:
                op = url_row.operator("wm.url_open", text=src["filename"], icon="URL")
                op.url = src["url"]


def menu_import(self, context):
    self.layout.operator(IMPORT_SCENE_OT_vchat_world.bl_idname, text="V-Chat world (.wdb)")


def menu_export(self, context):
    self.layout.operator(EXPORT_SCENE_OT_vchat_world.bl_idname, text="V-Chat world (folder)")


CLASSES = (VChatObject, VChatWorld, VCHAT_OT_detect_originals, VCHAT_OT_import_originals,
           VCHAT_OT_save_originals_config, VChatWorldsPreferences,
           IMPORT_SCENE_OT_vchat_world, EXPORT_SCENE_OT_vchat_world,
           OBJECT_PT_vchat, SCENE_PT_vchat)


def register():
    for cls in CLASSES:
        bpy.utils.register_class(cls)
    bpy.types.Object.vchat = PointerProperty(type=VChatObject)
    bpy.types.Scene.vchat = PointerProperty(type=VChatWorld)
    bpy.types.TOPBAR_MT_file_import.append(menu_import)
    bpy.types.TOPBAR_MT_file_export.append(menu_export)


def unregister():
    bpy.types.TOPBAR_MT_file_import.remove(menu_import)
    bpy.types.TOPBAR_MT_file_export.remove(menu_export)
    del bpy.types.Scene.vchat
    del bpy.types.Object.vchat
    for cls in reversed(CLASSES):
        bpy.utils.unregister_class(cls)
