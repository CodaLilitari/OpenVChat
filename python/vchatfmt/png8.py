"""A small reader and writer for 8-bit palette PNGs, the kind V-Chat avatars are.

Only what avatars need: 8 bits per pixel, a palette, no interlacing. Other PNGs
raise FormatError. Pure Python, using only zlib.
"""
import struct
import zlib
from dataclasses import dataclass, field
from typing import List, Optional, Tuple

from ._binary import FormatError, check_picture_size, inflate

SIGNATURE = b"\x89PNG\r\n\x1a\n"


@dataclass
class IndexedImage:
    width: int
    height: int
    pixels: bytearray                       # one palette index per pixel, row by row
    palette: List[Tuple[int, int, int]] = field(default_factory=list)
    alpha: Optional[bytes] = None           # a tRNS chunk, if the file had one
    chunks: List[str] = field(default_factory=list)   # chunk types, in file order

    def row(self, y):
        return self.pixels[y * self.width:(y + 1) * self.width]

    def crop(self, x, y, w, h):
        out = bytearray()
        for yy in range(y, y + h):
            start = yy * self.width + x
            out += self.pixels[start:start + w]
        return IndexedImage(w, h, out, list(self.palette), self.alpha)

    def index_of(self, rgb):
        """Every palette index holding this colour."""
        return [i for i, c in enumerate(self.palette) if tuple(c) == tuple(rgb)]


def _chunks(data):
    if data[:8] != SIGNATURE:
        raise FormatError("not a PNG file")
    pos = 8
    while pos + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if len(body) != length or pos + 12 + length > len(data):
            raise FormatError(f"the {kind.decode('latin-1')} chunk is cut short")
        crc, = struct.unpack(">I", data[pos + 8 + length:pos + 12 + length])
        if zlib.crc32(kind + body) != crc:
            raise FormatError(f"the {kind.decode('latin-1')} chunk has a bad checksum")
        yield kind.decode("latin-1"), body
        pos += 12 + length
        if kind == b"IEND":
            return
    raise FormatError("the PNG has no IEND chunk")


def unpack_header(body):
    """The IHDR fields, once the size they claim is one we would hold."""
    if len(body) != 13:
        raise FormatError("the PNG's IHDR chunk has the wrong length")
    header = struct.unpack(">IIBBBBB", body)
    check_picture_size(header[0], header[1])
    return header


def _paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def read(data) -> IndexedImage:
    header = None
    palette, alpha, idat, kinds = [], None, bytearray(), []
    for kind, body in _chunks(bytes(data)):
        kinds.append(kind)
        if kind == "IHDR":
            header = unpack_header(body)
        elif kind == "PLTE":
            if len(body) % 3:
                raise FormatError("the palette's length is not a multiple of 3")
            palette = [tuple(body[i:i + 3]) for i in range(0, len(body), 3)]
        elif kind == "tRNS":
            alpha = body
        elif kind == "IDAT":
            idat += body
    if header is None:
        raise FormatError("the PNG has no IHDR chunk")
    width, height, depth, colour_type, _, _, interlace = header
    if colour_type != 3 or depth != 8:
        raise FormatError(f"not an 8-bit palette image (bit depth {depth}, colour type {colour_type})")
    if interlace:
        raise FormatError("interlaced PNGs are not supported")
    stride = width + 1
    raw = inflate(idat, stride * height)
    if len(raw) < stride * height:
        raise FormatError("the image data is cut short")
    pixels = bytearray(width * height)
    prev = bytearray(width)
    for y in range(height):
        kind = raw[y * stride]
        line = bytearray(raw[y * stride + 1:(y + 1) * stride])
        if kind == 1:
            for x in range(1, width):
                line[x] = (line[x] + line[x - 1]) & 0xFF
        elif kind == 2:
            for x in range(width):
                line[x] = (line[x] + prev[x]) & 0xFF
        elif kind == 3:
            for x in range(width):
                left = line[x - 1] if x else 0
                line[x] = (line[x] + ((left + prev[x]) >> 1)) & 0xFF
        elif kind == 4:
            for x in range(width):
                left = line[x - 1] if x else 0
                up_left = prev[x - 1] if x else 0
                line[x] = (line[x] + _paeth(left, prev[x], up_left)) & 0xFF
        elif kind != 0:
            raise FormatError(f"unknown PNG filter type {kind}")
        pixels[y * width:(y + 1) * width] = line
        prev = line
    return IndexedImage(width, height, pixels, palette, alpha, kinds)


def load(path) -> IndexedImage:
    with open(path, "rb") as f:
        return read(f.read())


def _chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def write(image: IndexedImage, dpi=None) -> bytes:
    """Encodes an image. dpi adds a pHYs chunk, as the shipped avatars have."""
    if len(image.pixels) != image.width * image.height:
        raise FormatError("the pixel count does not match the image size")
    if not 1 <= len(image.palette) <= 256:
        raise FormatError("a palette image needs 1 to 256 palette entries")
    if image.pixels and max(image.pixels) >= len(image.palette):
        raise FormatError("a pixel uses a palette entry that does not exist")
    out = SIGNATURE
    out += _chunk(b"IHDR", struct.pack(">IIBBBBB", image.width, image.height, 8, 3, 0, 0, 0))
    out += _chunk(b"PLTE", b"".join(bytes(c) for c in image.palette))
    if image.alpha:
        out += _chunk(b"tRNS", bytes(image.alpha))
    if dpi:
        per_metre = round(dpi / 0.0254)
        out += _chunk(b"pHYs", struct.pack(">IIB", per_metre, per_metre, 1))
    raw = bytearray()
    for y in range(image.height):
        raw.append(0)
        raw += image.row(y)
    out += _chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    out += _chunk(b"IEND", b"")
    return out


def save(image: IndexedImage, path, dpi=None):
    with open(path, "wb") as f:
        f.write(write(image, dpi))
