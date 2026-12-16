"""Converting between V-Chat's Direct3D space and Blender's.

V-Chat uses Direct3D Retained Mode: left-handed, y up, row vectors. Blender is
right-handed, z up, column vectors. Swapping y and z turns one into the other
and leaves every rendered picture the same. Because it is a mirror, the order
of each face's corners must be reversed to keep its front facing out: Direct3D
shows faces whose corners run clockwise, Blender counter-clockwise.
"""
import math

from mathutils import Matrix

SWAP = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))
# Blender's lights and cameras look down their local -Z; Direct3D frames look down +z.
LOOK = Matrix.Rotation(math.radians(90.0), 4, "X")
LOOK_BACK = LOOK.inverted()
IDENTITY = Matrix.Identity(4)


def offset(obj):
    """How an object's Blender axes sit in its V-Chat frame: turned for lights and cameras, else unchanged.

    A frame's Blender world matrix is its V-Chat world matrix times this offset.
    """
    return LOOK if obj is not None and obj.type in ("CAMERA", "LIGHT") else IDENTITY


def split_shear(m):
    """m as (basis, rest): basis is what an object's location, rotation and scale can hold, rest @ basis == m.

    Direct3D frames can carry shear (a parent's uneven scale folded into a turned child); Blender objects
    cannot, so the rest goes into the object's parent-inverse matrix.
    """
    loc, rot, scale = m.decompose()
    basis = Matrix.LocRotScale(loc, rot, scale)
    return basis, m @ basis.inverted_safe()


def has_shear(m, tolerance=1e-6):
    basis, _ = split_shear(m)
    size = max(1.0, max(abs(m[i][j]) for i in range(3) for j in range(3)))
    return any(abs(m[i][j] - basis[i][j]) > tolerance * size for i in range(3) for j in range(3))


def is_identity(m, tolerance=1e-5):
    return all(abs(m[i][j] - (1.0 if i == j else 0.0)) <= tolerance for i in range(4) for j in range(4))


def point(v):
    """A Direct3D point as a Blender point, and the other way round (the swap is its own inverse)."""
    return (v[0], v[2], v[1])


def matrix_from_d3d(m):
    """Sixteen floats of a Direct3D frame transform, as a Blender matrix."""
    rows = Matrix((m[0:4], m[4:8], m[8:12], m[12:16]))
    return SWAP @ rows.transposed() @ SWAP


def matrix_to_d3d(mb):
    """A Blender matrix as sixteen floats of a Direct3D frame transform."""
    rows = (SWAP @ mb @ SWAP).transposed()
    return tuple(float(rows[r][c]) for r in range(4) for c in range(4))


SPIN_UNIT = math.pi / 1800.0      # SPINxxxx counts tenths of a degree per update


def spin_from_angle(angle):
    return int(round(angle / SPIN_UNIT))
