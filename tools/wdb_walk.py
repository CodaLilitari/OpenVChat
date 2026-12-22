#!/usr/bin/env python3
"""Walks V-Chat 2.0 world files (world.wdb) from end to end.

It follows the layout in docs/formats.md, which was written from V-Chat's own
reader (vcgfx20.dll) and V-Chat Author 1.1's writer. For each file it reports
whether the walk ended exactly at the last byte, and what the world contains:
frames, meshes, faces, walls, textures, and objects whose names have a meaning.

Usage: tools/wdb_walk.py <world.wdb> [<world.wdb> ...]
Exit status: 0 if every file walked to its end, 1 otherwise.

OpenVChat ships no world files; run it on your own copies.
"""
import collections
import struct
import sys

SPECIAL_PREFIXES = ("anim", "spin", "portal", "_cd", "wire")


class Reader:
    def __init__(self, data):
        self.data, self.pos = data, 0

    def take(self, n):
        if self.pos + n > len(self.data):
            raise EOFError(f"needed {n} bytes at offset {self.pos}, file is {len(self.data)}")
        chunk = self.data[self.pos:self.pos + n]
        self.pos += n
        return chunk

    def u8(self):
        return self.take(1)[0]

    def u16(self):
        return struct.unpack("<H", self.take(2))[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def f32(self):
        return struct.unpack("<f", self.take(4))[0]

    def f64(self):
        return struct.unpack("<d", self.take(8))[0]

    def str8(self):
        return self.take(self.u8()).decode("latin-1")


def read_mesh(r, stats):
    vertices = r.u16()
    r.take(12 * vertices)
    normals = r.u16()
    r.take(12 * normals)
    faces = r.u16()
    face_bytes = r.u16()
    values = struct.unpack(f"<{face_bytes // 2}H", r.take(face_bytes))
    i = counted = 0
    while True:
        corners = values[i]
        i += 1
        if corners == 0:
            break
        i += corners * (2 if normals else 1)
        counted += 1
    if i != len(values) or counted != faces:
        raise ValueError(f"face data holds {counted} faces in {i} values; header says {faces} faces in {len(values)}")
    stats["colour_source"][r.u8()] += 1
    stats["quality"][r.u8()] += 1
    r.take(8 * vertices)   # texture coordinates
    r.take(4 * vertices)   # vertex colours
    for _ in range(r.u8()):
        r.u32()            # colour
        texture = r.str8()
        if texture:
            stats["textures"].add(texture.lower())
        if r.u8():
            r.f32()        # ignored by the client
            r.f32()        # specular power
    r.take(2 * faces)      # surface number and wrap flags for each face
    stats["meshes"] += 1
    stats["faces"] += faces


def read_frame(r, stats):
    name = r.str8().lower()
    r.take(64 + 12 + 12)   # transform, velocity, rotation axis
    if r.f32():
        stats["rotating"] += 1
    stats["frames"] += 1
    if name in ("avatar", "camera1"):
        stats["names"][name] += 1
    else:
        for prefix in SPECIAL_PREFIXES:
            if name.startswith(prefix):
                stats["names"][prefix] += 1
                break
    for _ in range(r.u16()):
        read_mesh(r, stats)
    for _ in range(r.u16()):
        light_type = r.u16()
        r.take(26)         # padding, colour, attenuation, penumbra, umbra
        stats["lights"][light_type] += 1
    for _ in range(r.u16()):
        read_frame(r, stats)


def walk(path):
    with open(path, "rb") as f:
        r = Reader(f.read())
    if r.take(4) != b"WDBV":
        raise ValueError("no WDBV stamp")
    version = r.u32()
    if version != 4:
        raise ValueError(f"version {version}, expected 4")
    stats = {
        "background": r.u32(),
        "walls": r.u16(),
        "frames": 0, "meshes": 0, "faces": 0, "rotating": 0,
        "colour_source": collections.Counter(), "quality": collections.Counter(),
        "lights": collections.Counter(), "names": collections.Counter(), "textures": set(),
    }
    r.take(32 * stats["walls"])
    stats["top"], stats["bottom"] = r.f64(), r.f64()
    read_frame(r, stats)
    return r.pos, len(r.data), stats


def main(paths):
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="backslashreplace")       # file names in any language
    if not paths:
        print(__doc__.strip())
        return 1
    failures = 0
    for path in paths:
        try:
            end, size, s = walk(path)
        except (EOFError, ValueError, struct.error) as error:
            failures += 1
            print(f"{path}: FAILED: {error}")
            continue
        if end != size:
            failures += 1
        status = "ok" if end == size else f"stopped at {end} of {size} bytes"
        names = " ".join(f"{k}={v}" for k, v in sorted(s["names"].items()))
        print(f"{path}: {status}; background {s['background']:08x}, {s['walls']} walls, "
              f"heights {s['bottom']:.2f} to {s['top']:.2f}, {s['frames']} frames, {s['meshes']} meshes, "
              f"{s['faces']} faces, {len(s['textures'])} textures, {s['rotating']} rotating; {names}")
    print(f"{len(paths) - failures} of {len(paths)} files walked to their last byte")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
