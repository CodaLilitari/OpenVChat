"""V-Chat 2.0 world files (world.wdb).

The layout is described in docs/formats.md. It was worked out from V-Chat's own
reader (vcgfx20.dll) and V-Chat Author 1.1's writer, and every world file we
have reads and writes back byte for byte.

    world = wdb.load("world.wdb")
    for frame, depth in world.walk():
        print("  " * depth + frame.name)
    world.save("copy.wdb")
"""
from dataclasses import dataclass, field
from typing import List, Optional, Tuple

from ._binary import MAX_FRAME_DEPTH, FormatError, Reader, Writer

STAMP = b"WDBV"
VERSION = 4

# Mesh drawing quality, as the client maps it onto Direct3D Retained Mode.
QUALITY_WIREFRAME = 0
QUALITY_UNLIT = 1
QUALITY_FLAT = 2
QUALITY_GOURAUD = 3      # the client treats every value from 3 up the same way

COLOUR_FROM_FACE = 0
COLOUR_FROM_VERTEX = 1

# Light types (Direct3D Retained Mode's numbering).
LIGHT_AMBIENT = 0
LIGHT_POINT = 1
LIGHT_SPOT = 2
LIGHT_DIRECTIONAL = 3
LIGHT_PARALLEL_POINT = 4

WRAP_U = 1
WRAP_V = 2

IDENTITY = (1.0, 0.0, 0.0, 0.0,
            0.0, 1.0, 0.0, 0.0,
            0.0, 0.0, 1.0, 0.0,
            0.0, 0.0, 0.0, 1.0)

Vec3 = Tuple[float, float, float]


@dataclass
class Wall:
    """One collision wall: a segment on the ground plane (x and z; y is up)."""
    x1: float
    z1: float
    x2: float
    z2: float


@dataclass
class Light:
    type: int = LIGHT_AMBIENT
    colour: int = 0xFFFFFFFF
    constant: float = 1.0
    linear: float = 0.0
    quadratic: float = 0.0
    penumbra: float = 0.0
    umbra: float = 0.0
    padding: bytes = b"\0\0"   # V-Chat Author leaves junk here; kept so files round-trip


@dataclass
class Surface:
    """An entry in a mesh's surface table: colour, texture and material."""
    colour: int = 0xFFFFFFFF
    texture: str = ""
    material_flag: int = 0     # 0: no material. The shipped files use 1 when there is one.
    material_unused: float = 0.0
    specular_power: float = 0.0


@dataclass
class Face:
    vertices: List[int]
    normals: List[int] = field(default_factory=list)   # empty when the mesh has no normals
    surface: int = 0
    flags: int = 0             # WRAP_U, WRAP_V


@dataclass
class Mesh:
    vertices: List[Vec3] = field(default_factory=list)
    normals: List[Vec3] = field(default_factory=list)
    faces: List[Face] = field(default_factory=list)
    colour_source: int = COLOUR_FROM_FACE
    quality: int = QUALITY_UNLIT
    uvs: List[Tuple[float, float]] = field(default_factory=list)
    vertex_colours: List[int] = field(default_factory=list)
    surfaces: List[Surface] = field(default_factory=list)


@dataclass
class Frame:
    name: str = ""
    transform: Tuple[float, ...] = IDENTITY
    velocity: Vec3 = (0.0, 0.0, 0.0)
    rotation_axis: Vec3 = (0.0, 0.0, 0.0)
    rotation_angle: float = 0.0   # radians per update; 0 for still objects
    meshes: List[Mesh] = field(default_factory=list)
    lights: List[Light] = field(default_factory=list)
    children: List["Frame"] = field(default_factory=list)


@dataclass
class World:
    background: int = 0xFF000000
    walls: List[Wall] = field(default_factory=list)
    top: float = 0.0           # highest y an avatar may reach
    bottom: float = 0.0        # lowest y an avatar may reach
    root: Frame = field(default_factory=Frame)
    version: int = VERSION

    def walk(self):
        """Yields (frame, depth) for every frame, depth first."""
        stack = [(self.root, 0)]
        while stack:
            frame, depth = stack.pop()
            yield frame, depth
            stack.extend((child, depth + 1) for child in reversed(frame.children))

    def find(self, name) -> Optional[Frame]:
        """The first frame with this name, ignoring case, or None."""
        name = name.lower()
        for frame, _ in self.walk():
            if frame.name.lower() == name:
                return frame
        return None

    def textures(self):
        """The texture file names the world uses, lower-cased, sorted."""
        names = set()
        for frame, _ in self.walk():
            for mesh in frame.meshes:
                for surface in mesh.surfaces:
                    if surface.texture:
                        names.add(surface.texture.lower())
        return sorted(names)

    def problems(self):
        """Things the V-Chat client would reject or mishandle. Empty when all is well."""
        found = []
        for frame, _ in self.walk():
            where = f"frame {frame.name!r}" if frame.name else "the root frame"
            for i, mesh in enumerate(frame.meshes):
                found += [f"{where}, mesh {i}: {p}" for p in _mesh_problems(mesh)]
        return found

    def to_bytes(self):
        w = Writer()
        w.bytes(STAMP)
        w.u32(self.version)
        w.u32(self.background)
        _count(w.u16, len(self.walls), "walls")
        for wall in self.walls:
            w.f64(wall.x1)
            w.f64(wall.z1)
            w.f64(wall.x2)
            w.f64(wall.z2)
        w.f64(self.top)
        w.f64(self.bottom)
        _write_frame(w, self.root)
        return w.getvalue()

    def save(self, path):
        with open(path, "wb") as f:
            f.write(self.to_bytes())


def read(data) -> World:
    """Reads a world from bytes. Raises FormatError if they are not a valid world."""
    r = Reader(data, "world.wdb")
    if r.take(4) != STAMP:
        raise FormatError("not a V-Chat world: no WDBV stamp")
    version = r.u32()
    if version != VERSION:
        raise FormatError(f"version {version}; V-Chat 2.0 reads only version {VERSION}")
    world = World(version=version, background=r.u32())
    world.walls = [Wall(r.f64(), r.f64(), r.f64(), r.f64()) for _ in range(r.u16())]
    world.top = r.f64()
    world.bottom = r.f64()
    world.root = _read_frame(r)
    if r.remaining():
        raise FormatError(f"{r.remaining()} bytes left over after the root frame")
    return world


def load(path) -> World:
    with open(path, "rb") as f:
        return read(f.read())


def _count(write, n, what, limit=0xFFFF):
    if n > limit:
        raise FormatError(f"too many {what}: {n}; the format allows {limit}")
    write(n)


def _read_frame(r, depth=0):
    if depth >= MAX_FRAME_DEPTH:
        raise FormatError(f"frames are nested more than {MAX_FRAME_DEPTH} deep")
    frame = Frame(name=r.str8())
    frame.transform = r.f32s(16)
    frame.velocity = r.f32s(3)
    frame.rotation_axis = r.f32s(3)
    frame.rotation_angle = r.f32()
    frame.meshes = [_read_mesh(r) for _ in range(r.u16())]
    for _ in range(r.u16()):
        light = Light(type=r.u16(), padding=r.take(2), colour=r.u32())
        light.constant, light.linear, light.quadratic, light.penumbra, light.umbra = r.f32s(5)
        frame.lights.append(light)
    frame.children = [_read_frame(r, depth + 1) for _ in range(r.u16())]
    return frame


def _write_frame(w, frame):
    w.str8(frame.name, "frame name")
    if len(frame.transform) != 16:
        raise FormatError(f"frame {frame.name!r}: the transform needs 16 numbers")
    w.f32s(frame.transform)
    w.f32s(frame.velocity)
    w.f32s(frame.rotation_axis)
    w.f32(frame.rotation_angle)
    _count(w.u16, len(frame.meshes), "meshes in one frame")
    for mesh in frame.meshes:
        _write_mesh(w, mesh)
    _count(w.u16, len(frame.lights), "lights in one frame")
    for light in frame.lights:
        w.u16(light.type)
        if len(light.padding) != 2:
            raise FormatError("a light's padding must be 2 bytes")
        w.bytes(light.padding)
        w.u32(light.colour)
        w.f32s((light.constant, light.linear, light.quadratic, light.penumbra, light.umbra))
    _count(w.u16, len(frame.children), "child frames")
    for child in frame.children:
        _write_frame(w, child)


def _read_mesh(r):
    mesh = Mesh()
    mesh.vertices = [r.f32s(3) for _ in range(r.u16())]
    mesh.normals = [r.f32s(3) for _ in range(r.u16())]
    face_count = r.u16()
    face_bytes = r.u16()
    if face_bytes % 2:
        raise FormatError(f"face data of {face_bytes} bytes is not a whole number of 16-bit values")
    data = Reader(r.take(face_bytes), "face data")
    has_normals = bool(mesh.normals)
    while True:
        corners = data.u16()
        if corners == 0:
            break
        face = Face(vertices=[])
        for _ in range(corners):
            face.vertices.append(data.u16())
            if has_normals:
                face.normals.append(data.u16())
        mesh.faces.append(face)
    if data.remaining():
        raise FormatError(f"{data.remaining()} bytes after the end of the face data")
    if len(mesh.faces) != face_count:
        raise FormatError(f"face data holds {len(mesh.faces)} faces, but the mesh says {face_count}")
    mesh.colour_source = r.u8()
    mesh.quality = r.u8()
    mesh.uvs = [r.f32s(2) for _ in mesh.vertices]
    mesh.vertex_colours = [r.u32() for _ in mesh.vertices]
    for _ in range(r.u8()):
        surface = Surface(colour=r.u32(), texture=r.str8(), material_flag=r.u8())
        if surface.material_flag:
            surface.material_unused = r.f32()
            surface.specular_power = r.f32()
        mesh.surfaces.append(surface)
    for face in mesh.faces:
        face.surface = r.u8()
        face.flags = r.u8()
    return mesh


def _write_mesh(w, mesh):
    for p in _mesh_problems(mesh, structural_only=True):
        raise FormatError(p)
    _count(w.u16, len(mesh.vertices), "vertices in one mesh")
    for v in mesh.vertices:
        w.f32s(v)
    _count(w.u16, len(mesh.normals), "normals in one mesh")
    for n in mesh.normals:
        w.f32s(n)
    _count(w.u16, len(mesh.faces), "faces in one mesh")
    data = Writer()
    for face in mesh.faces:
        data.u16(len(face.vertices))
        for i, v in enumerate(face.vertices):
            data.u16(v)
            if mesh.normals:
                data.u16(face.normals[i])
    data.u16(0)
    face_data = data.getvalue()
    _count(w.u16, len(face_data), "bytes of face data in one mesh (split the mesh)")
    w.bytes(face_data)
    w.u8(mesh.colour_source)
    w.u8(mesh.quality)
    for uv in mesh.uvs:
        w.f32s(uv)
    for c in mesh.vertex_colours:
        w.u32(c)
    _count(w.u8, len(mesh.surfaces), "surfaces in one mesh", 0xFF)
    for s in mesh.surfaces:
        w.u32(s.colour)
        w.str8(s.texture, "texture name")
        w.u8(s.material_flag)
        if s.material_flag:
            w.f32(s.material_unused)
            w.f32(s.specular_power)
    for face in mesh.faces:
        w.u8(face.surface)
        w.u8(face.flags)


def _mesh_problems(mesh, structural_only=False):
    found = []
    n = len(mesh.vertices)
    if len(mesh.uvs) != n:
        found.append(f"{len(mesh.uvs)} texture coordinates for {n} vertices")
    if len(mesh.vertex_colours) != n:
        found.append(f"{len(mesh.vertex_colours)} vertex colours for {n} vertices")
    for i, face in enumerate(mesh.faces):
        if not face.vertices:
            found.append(f"face {i} has no vertices")
        if mesh.normals and len(face.normals) != len(face.vertices):
            found.append(f"face {i} needs one normal index per corner")
        if not mesh.normals and face.normals:
            found.append(f"face {i} has normal indices, but the mesh has no normals")
    if structural_only:
        return found
    for i, face in enumerate(mesh.faces):
        if any(v >= n for v in face.vertices):
            found.append(f"face {i} uses a vertex the mesh does not have")
        if any(k >= len(mesh.normals) for k in face.normals):
            found.append(f"face {i} uses a normal the mesh does not have")
        if face.surface >= len(mesh.surfaces):
            found.append(f"face {i} uses surface {face.surface}, but the mesh has {len(mesh.surfaces)}")
    return found
