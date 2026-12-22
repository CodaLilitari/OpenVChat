"""Little-endian readers and writers shared by the format modules."""
import math
import struct
import zlib

from . import letters


class FormatError(ValueError):
    """The data does not follow the format."""


# Worlds and avatars come from strangers, so nothing in a file may ask for more than it can
# plausibly need. V-Chat's largest texture has 1.2 million pixels and its deepest world nests
# 7 frames; these limits sit far above that and leave room for HD packs (8192 x 8192).
MAX_PICTURE_PIXELS = 1 << 26
MAX_FRAME_DEPTH = 64


def check_picture_size(width, height):
    if width * height > MAX_PICTURE_PIXELS:
        raise FormatError(f"a picture of {width} x {height} is larger than this reader accepts")


def inflate(data, limit):
    """Decompresses at most limit bytes: a small file must not be able to fill the memory."""
    if limit <= 0:
        return b""
    try:
        return zlib.decompressobj().decompress(bytes(data), limit)
    except zlib.error as error:
        raise FormatError(f"the image data is damaged: {error}")


class F32(float):
    """A 32-bit float that remembers its exact bits.

    Floats read from a file keep the four bytes they came from, so writing
    them back reproduces the file exactly, NaN payloads included. Any float
    made by arithmetic is a plain float again.
    """

    __slots__ = ("raw",)

    def __new__(cls, raw):
        value = float(struct.unpack("<f", raw)[0])
        obj = super().__new__(cls, value)
        obj.raw = bytes(raw)
        return obj


def pack_f32(value):
    raw = getattr(value, "raw", None)
    if raw is not None:
        return raw
    if math.isnan(value):
        return b"\x00\x00\xc0\x7f"
    return struct.pack("<f", value)


class Reader:
    def __init__(self, data, what="data"):
        self.data = memoryview(bytes(data))
        self.pos = 0
        self.what = what

    def take(self, n):
        if n < 0 or self.pos + n > len(self.data):
            raise FormatError(
                f"{self.what}: needed {n} bytes at offset {self.pos}, but only {len(self.data) - self.pos} remain")
        chunk = bytes(self.data[self.pos:self.pos + n])
        self.pos += n
        return chunk

    def remaining(self):
        return len(self.data) - self.pos

    def u8(self):
        return self.take(1)[0]

    def u16(self):
        return struct.unpack("<H", self.take(2))[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def f32(self):
        return F32(self.take(4))

    def f64(self):
        return struct.unpack("<d", self.take(8))[0]

    def f32s(self, n):
        return tuple(F32(self.take(4)) for _ in range(n))

    def str8(self):
        return letters.read(self.take(self.u8()))


class Writer:
    def __init__(self):
        self.out = bytearray()

    def bytes(self, data):
        self.out += data

    def u8(self, v):
        self.out += struct.pack("<B", v)

    def u16(self, v):
        self.out += struct.pack("<H", v)

    def u32(self, v):
        self.out += struct.pack("<I", v)

    def f32(self, v):
        self.out += pack_f32(v)

    def f64(self, v):
        self.out += struct.pack("<d", v)

    def f32s(self, values):
        for v in values:
            self.f32(v)

    def str8(self, text, what="name"):
        raw = letters.write(text)
        if len(raw) > 255:
            raise FormatError(f"{what} is {len(raw)} bytes long; the limit is 255")
        self.u8(len(raw))
        self.out += raw

    def getvalue(self):
        return bytes(self.out)
