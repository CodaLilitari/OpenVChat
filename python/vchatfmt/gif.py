"""A small GIF reader and writer, for V-Chat world textures.

Reads the first image of a GIF (GIF87a or GIF89a, interlaced or not) onto its
logical screen as an 8-bit palette image, and writes palette images as GIF89a.
Pure Python. V-Chat treats pure green as transparent, so no transparency
extension is written; one that a file has is reported as `transparent`.
"""
from typing import Optional

from ._binary import FormatError, check_picture_size
from .png8 import IndexedImage


class GifImage(IndexedImage):
    transparent: Optional[int] = None


def _sub_blocks(data, pos):
    """Joins a chain of data sub-blocks. A file cut short yields what is there, as other readers do."""
    out = bytearray()
    while True:
        if pos >= len(data):
            return bytes(out), pos
        n = data[pos]
        pos += 1
        if n == 0:
            return bytes(out), pos
        out += data[pos:pos + n]
        pos += n


def _lzw_decode(data, min_size, count):
    clear, end = 1 << min_size, (1 << min_size) + 1
    size, next_code = min_size + 1, end + 1
    table = [bytes([i]) for i in range(clear)] + [b"", b""]
    out = bytearray()
    prev = None
    bits = nbits = pos = 0
    while len(out) < count:
        while nbits < size:
            if pos >= len(data):
                return bytes(out)
            bits |= data[pos] << nbits
            pos += 1
            nbits += 8
        code = bits & ((1 << size) - 1)
        bits >>= size
        nbits -= size
        if code == clear:
            size, next_code = min_size + 1, end + 1
            del table[end + 1:]
            prev = None
            continue
        if code == end:
            break
        if prev is None:
            if code >= len(table):
                break                     # damaged data: keep what decoded, as other readers do
            out += table[code]
            prev = code
            continue
        if code < len(table):
            entry = table[code]
            added = table[prev] + entry[:1]
        elif code == next_code:
            entry = added = table[prev] + table[prev][:1]
        else:
            break                         # damaged data: keep what decoded
        out += entry
        if next_code < 4096:
            table.append(added)
            next_code += 1
            if next_code == (1 << size) and size < 12:
                size += 1
        prev = code
    return bytes(out[:count])


def read(data) -> GifImage:
    try:
        return _read(bytes(data))
    except IndexError:
        raise FormatError("the GIF is cut short")


def _read(data) -> GifImage:
    if data[:6] not in (b"GIF87a", b"GIF89a"):
        raise FormatError("not a GIF file")
    width = int.from_bytes(data[6:8], "little")
    height = int.from_bytes(data[8:10], "little")
    packed, background = data[10], data[11]
    pos = 13
    check_picture_size(width, height)
    palette = []
    if packed & 0x80:
        n = 2 << (packed & 7)
        palette = [tuple(data[pos + 3 * i:pos + 3 * i + 3]) for i in range(n)]
        pos += 3 * n
    transparent = None
    while pos < len(data):
        kind = data[pos]
        pos += 1
        if kind == 0x21:
            label = data[pos]
            body, pos = _sub_blocks(data, pos + 1)
            if label == 0xF9 and len(body) >= 4 and body[0] & 1:
                transparent = body[3]
        elif kind == 0x2C:
            left, top, w, h = (int.from_bytes(data[pos + i:pos + i + 2], "little") for i in (0, 2, 4, 6))
            flags = data[pos + 8]
            pos += 9
            check_picture_size(w, h)
            local = palette
            if flags & 0x80:
                n = 2 << (flags & 7)
                local = [tuple(data[pos + 3 * i:pos + 3 * i + 3]) for i in range(n)]
                pos += 3 * n
            min_size = data[pos]
            if not 2 <= min_size <= 11:
                raise FormatError("the GIF's code size is out of range")
            stream, pos = _sub_blocks(data, pos + 1)
            pixels = _lzw_decode(stream, min_size, w * h)
            pixels += bytes(w * h - len(pixels))
            if flags & 0x40:                      # interlaced: put the rows back in order
                rows = [pixels[i * w:(i + 1) * w] for i in range(h)]
                order = [y for start, step in ((0, 8), (4, 8), (2, 4), (1, 2)) for y in range(start, h, step)]
                ordered = [b""] * h
                for row, y in zip(rows, order):
                    ordered[y] = row
                pixels = b"".join(ordered)
            canvas = bytearray([background if background < max(len(local), 1) else 0]) * (width * height)
            for y in range(h):
                if 0 <= top + y < height:
                    row = pixels[y * w:(y + 1) * w][:max(0, width - left)]
                    start = (top + y) * width + left
                    canvas[start:start + len(row)] = row
            image = GifImage(width, height, canvas, [tuple(c) for c in local])
            image.transparent = transparent
            return image
        elif kind == 0x3B:
            break
        # Anything else is a stray byte; some shipped textures have a few. Skip it, as other readers do.
    raise FormatError("the GIF has no image")


def load(path) -> GifImage:
    with open(path, "rb") as f:
        return read(f.read())


def _lzw_encode(pixels, min_size):
    clear, end = 1 << min_size, (1 << min_size) + 1
    out = bytearray()
    state = {"bits": 0, "n": 0}

    def emit(code, size):
        state["bits"] |= code << state["n"]
        state["n"] += size
        while state["n"] >= 8:
            out.append(state["bits"] & 0xFF)
            state["bits"] >>= 8
            state["n"] -= 8

    size, next_code, table = min_size + 1, end + 1, {}
    emit(clear, size)
    prefix = None
    for c in pixels:
        if prefix is None:
            prefix = c
            continue
        key = (prefix, c)
        if key in table:
            prefix = table[key]
            continue
        emit(prefix, size)
        table[key] = next_code
        if next_code == (1 << size) and size < 12:
            size += 1
        next_code += 1
        if next_code == 4096:
            emit(clear, size)
            size, next_code, table = min_size + 1, end + 1, {}
        prefix = c
    if prefix is not None:
        emit(prefix, size)
    emit(end, size)
    if state["n"]:
        out.append(state["bits"] & 0xFF)
    return bytes(out)


def write(image: IndexedImage) -> bytes:
    """Encodes a palette image as GIF89a, with no transparency extension."""
    if len(image.pixels) != image.width * image.height:
        raise FormatError("the pixel count does not match the image size")
    if not 1 <= len(image.palette) <= 256:
        raise FormatError("a GIF needs 1 to 256 palette entries")
    if image.pixels and max(image.pixels) >= len(image.palette):
        raise FormatError("a pixel uses a palette entry that does not exist")
    bits = max(1, (len(image.palette) - 1).bit_length())
    table = list(image.palette) + [(0, 0, 0)] * ((1 << bits) - len(image.palette))
    out = bytearray(b"GIF89a")
    out += image.width.to_bytes(2, "little") + image.height.to_bytes(2, "little")
    out += bytes((0x80 | ((bits - 1) << 4) | (bits - 1), 0, 0))
    out += b"".join(bytes(c) for c in table)
    out += b"\x2C" + bytes(4) + image.width.to_bytes(2, "little") + image.height.to_bytes(2, "little") + b"\x00"
    min_size = max(2, bits)
    data = _lzw_encode(image.pixels, min_size)
    out.append(min_size)
    for i in range(0, len(data), 255):
        chunk = data[i:i + 255]
        out.append(len(chunk))
        out += chunk
    out += b"\x00\x3B"
    return bytes(out)


def save(image: IndexedImage, path):
    with open(path, "wb") as f:
        f.write(write(image))
