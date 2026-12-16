"""Exports a V-Chat world's geometry as Wavefront OBJ, for viewing in Blender and other tools.

V-Chat uses Direct3D's left-handed coordinates (y up). OBJ files are normally
right-handed, so the export flips z and reverses each face's winding. Texture
v stays as it is: V-Chat's loaders hand Direct3D bottom-up bitmaps, so its v
already runs up from the image's bottom, as OBJ's does. Materials go in a companion .mtl file that names the
world's textures (V-Chat keeps them as GIF files in the world's Images folder).
"""
import os

from . import wdb


def _multiply(a, b):
    return tuple(sum(a[r * 4 + k] * b[k * 4 + c] for k in range(4)) for r in range(4) for c in range(4))


def _apply(m, v):
    x, y, z = v
    return (x * m[0] + y * m[4] + z * m[8] + m[12],
            x * m[1] + y * m[5] + z * m[9] + m[13],
            x * m[2] + y * m[6] + z * m[10] + m[14])


def _apply_direction(m, v):
    x, y, z = v
    return (x * m[0] + y * m[4] + z * m[8],
            x * m[1] + y * m[5] + z * m[9],
            x * m[2] + y * m[6] + z * m[10])


def world_matrices(world):
    """Yields (frame, matrix) with each frame's transform to world space."""
    stack = [(world.root, wdb.IDENTITY)]
    while stack:
        frame, parent = stack.pop()
        matrix = _multiply(tuple(frame.transform), parent)
        yield frame, matrix
        stack.extend((child, matrix) for child in reversed(frame.children))


def export(world, obj_path, image_folder="Images"):
    """Writes obj_path and a .mtl beside it. Returns (vertex count, face count)."""
    mtl_path = os.path.splitext(obj_path)[0] + ".mtl"
    materials = {}
    lines = [f"# V-Chat world exported by OpenVChat's vchatfmt", f"mtllib {os.path.basename(mtl_path)}"]
    base_v = base_vt = 1
    total_faces = 0
    for frame, matrix in world_matrices(world):
        if not frame.meshes:
            continue
        lines.append(f"o {frame.name or 'root'}")
        for mesh in frame.meshes:
            for v in mesh.vertices:
                x, y, z = _apply(matrix, v)
                lines.append(f"v {x:.6g} {y:.6g} {-z:.6g}")
            for u, v in mesh.uvs:
                lines.append(f"vt {u:.6g} {v:.6g}")
            current = None
            for face in mesh.faces:
                surface = mesh.surfaces[face.surface] if face.surface < len(mesh.surfaces) else wdb.Surface()
                key = (surface.texture.lower(), surface.colour)
                if key not in materials:
                    materials[key] = f"m{len(materials)}"
                if materials[key] != current:
                    current = materials[key]
                    lines.append(f"usemtl {current}")
                corners = [f"{base_v + i}/{base_vt + i}" for i in reversed(face.vertices)]
                lines.append("f " + " ".join(corners))
                total_faces += 1
            base_v += len(mesh.vertices)
            base_vt += len(mesh.uvs)
    with open(obj_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    with open(mtl_path, "w", encoding="utf-8") as f:
        for (texture, colour), name in materials.items():
            r, g, b = (colour >> 16) & 0xFF, (colour >> 8) & 0xFF, colour & 0xFF
            f.write(f"newmtl {name}\nKd {r / 255:.4f} {g / 255:.4f} {b / 255:.4f}\n")
            if texture:
                f.write(f"map_Kd {image_folder}/{texture}\n")
            f.write("\n")
    return base_v - 1, total_faces
