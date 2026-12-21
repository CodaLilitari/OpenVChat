"""Full-colour pictures, for building avatars and textures from ordinary files and for drawing maps.

Reads PNG (every colour type and bit depth, interlaced or not) and GIF, and writes
RGB or RGBA PNG. Pixels are kept as RGBA bytes, top row first. Pure Python, using
only zlib.

    pic = image.load("logo.png")
    small = pic.resized(128, 128)
    image.save_png(small, "small.png")
"""
import struct
import zlib
from dataclasses import dataclass

from . import gif, png8
from ._binary import FormatError, inflate

GREEN = (0, 255, 0)


@dataclass
class Image:
    width: int
    height: int
    rgba: bytearray            # 4 bytes per pixel, row by row from the top

    @classmethod
    def blank(cls, width, height, colour=(0, 0, 0, 0)):
        return cls(width, height, bytearray(bytes(colour)) * (width * height))

    def pixel(self, x, y):
        i = 4 * (y * self.width + x)
        return tuple(self.rgba[i:i + 4])

    def crop(self, x, y, w, h):
        out = bytearray()
        for yy in range(y, y + h):
            start = 4 * (yy * self.width + x)
            out += self.rgba[start:start + 4 * w]
        return Image(w, h, out)

    def paste(self, other, x, y):
        for yy in range(other.height):
            src = 4 * yy * other.width
            dst = 4 * ((y + yy) * self.width + x)
            self.rgba[dst:dst + 4 * other.width] = other.rgba[src:src + 4 * other.width]

    def resized(self, width, height):
        """Box-filtered when shrinking, bilinear when growing, on premultiplied colour."""
        if (width, height) == (self.width, self.height):
            return Image(width, height, bytearray(self.rgba))
        out = bytearray(4 * width * height)
        src, sw, sh = self.rgba, self.width, self.height
        fx, fy = sw / width, sh / height
        for y in range(height):
            y0, y1 = y * fy, (y + 1) * fy
            for x in range(width):
                x0, x1 = x * fx, (x + 1) * fx
                if fx >= 1 and fy >= 1:
                    samples = _box(src, sw, sh, x0, y0, x1, y1)
                else:
                    samples = _bilinear(src, sw, sh, (x + 0.5) * fx - 0.5, (y + 0.5) * fy - 0.5)
                r, g, b, a = samples
                i = 4 * (y * width + x)
                if a > 0:
                    out[i:i + 4] = bytes((min(255, int(r / a * 255 + 0.5)), min(255, int(g / a * 255 + 0.5)),
                                          min(255, int(b / a * 255 + 0.5)), min(255, int(a + 0.5))))
        return Image(width, height, out)

    def flattened(self, background=GREEN, threshold=128):
        """Every pixel opaque: those under the threshold become the background colour (V-Chat's green)."""
        out = bytearray(self.rgba)
        for i in range(0, len(out), 4):
            if out[i + 3] < threshold:
                out[i:i + 4] = bytes(background) + b"\xff"
            else:
                out[i + 3] = 255
        return Image(self.width, self.height, out)

    def average_colour(self):
        """The mean colour of the opaque pixels, or None if there are none."""
        r = g = b = n = 0
        data = self.rgba
        step = max(1, (self.width * self.height) // 4096) * 4
        for i in range(0, len(data), step):
            if data[i + 3] >= 128:
                r += data[i]
                g += data[i + 1]
                b += data[i + 2]
                n += 1
        return (r // n, g // n, b // n) if n else None


def _box(src, sw, sh, x0, y0, x1, y1):
    r = g = b = a = w = 0.0
    for yy in range(int(y0), min(int(y1 + 0.999999), sh)):
        wy = min(y1, yy + 1) - max(y0, yy)
        if wy <= 0:
            continue
        row = 4 * yy * sw
        for xx in range(int(x0), min(int(x1 + 0.999999), sw)):
            wx = min(x1, xx + 1) - max(x0, xx)
            if wx <= 0:
                continue
            k = wx * wy
            i = row + 4 * xx
            pa = src[i + 3]
            r += src[i] * pa * k
            g += src[i + 1] * pa * k
            b += src[i + 2] * pa * k
            a += pa * k
            w += k
    if w == 0:
        return 0, 0, 0, 0
    return r / 255 / w, g / 255 / w, b / 255 / w, a / w


def _bilinear(src, sw, sh, x, y):
    x = min(max(x, 0.0), sw - 1.0)
    y = min(max(y, 0.0), sh - 1.0)
    xa, ya = int(x), int(y)
    xb, yb = min(xa + 1, sw - 1), min(ya + 1, sh - 1)
    tx, ty = x - xa, y - ya
    out = [0.0, 0.0, 0.0, 0.0]
    for xx, yy, k in ((xa, ya, (1 - tx) * (1 - ty)), (xb, ya, tx * (1 - ty)), (xa, yb, (1 - tx) * ty), (xb, yb, tx * ty)):
        i = 4 * (yy * sw + xx)
        pa = src[i + 3]
        out[0] += src[i] * pa / 255 * k
        out[1] += src[i + 1] * pa / 255 * k
        out[2] += src[i + 2] * pa / 255 * k
        out[3] += pa * k
    return out


# ---- reading --------------------------------------------------------------------------------------

def from_indexed(img, transparent=None, key_green=False):
    """An 8-bit palette image as RGBA. transparent: a palette index to make clear; key_green: pure green too."""
    table = []
    for i in range(256):
        c = tuple(img.palette[i]) if i < len(img.palette) else (0, 0, 0)
        alpha = 255
        if img.alpha is not None and i < len(img.alpha):
            alpha = img.alpha[i]
        if i == transparent or (key_green and c == GREEN):
            alpha = 0
        table.append(bytes(c) + bytes((alpha,)))
    return Image(img.width, img.height, bytearray(b"".join(table[p] for p in img.pixels)))


_ADAM7 = ((0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2))
_CHANNELS = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}


def _unfilter(raw, pos, width, height, bpp_bits, channels):
    """Returns (rows of unfiltered bytes, next position)."""
    stride = (width * bpp_bits * channels + 7) // 8
    bpp = max(1, (bpp_bits * channels) // 8)
    rows = []
    prev = bytearray(stride)
    for _ in range(height):
        if pos + 1 + stride > len(raw):
            raise FormatError("the image data is cut short")
        kind = raw[pos]
        line = bytearray(raw[pos + 1:pos + 1 + stride])
        pos += 1 + stride
        if kind == 1:
            for x in range(bpp, stride):
                line[x] = (line[x] + line[x - bpp]) & 0xFF
        elif kind == 2:
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 0xFF
        elif kind == 3:
            for x in range(stride):
                left = line[x - bpp] if x >= bpp else 0
                line[x] = (line[x] + ((left + prev[x]) >> 1)) & 0xFF
        elif kind == 4:
            for x in range(stride):
                left = line[x - bpp] if x >= bpp else 0
                up_left = prev[x - bpp] if x >= bpp else 0
                line[x] = (line[x] + png8._paeth(left, prev[x], up_left)) & 0xFF
        elif kind != 0:
            raise FormatError(f"unknown PNG filter type {kind}")
        rows.append(line)
        prev = line
    return rows, pos


def _samples(line, width, depth, channels):
    """One row's samples, scaled to 8 bits."""
    n = width * channels
    if depth == 8:
        return list(line[:n])
    if depth == 16:
        return [line[2 * i] for i in range(n)]
    per_byte = 8 // depth
    mask = (1 << depth) - 1
    out = []
    for i in range(n):
        byte = line[i // per_byte]
        out.append((byte >> (8 - depth * (i % per_byte + 1))) & mask)
    return out


def read_png(data):
    header, palette, trns, idat = None, [], None, bytearray()
    for kind, body in png8._chunks(bytes(data)):
        if kind == "IHDR":
            header = png8.unpack_header(body)
        elif kind == "PLTE":
            palette = [tuple(body[i:i + 3]) for i in range(0, len(body) - 2, 3)]
        elif kind == "tRNS":
            trns = body
        elif kind == "IDAT":
            idat += body
    if header is None:
        raise FormatError("the PNG has no IHDR chunk")
    width, height, depth, colour_type, _, _, interlace = header
    if colour_type not in _CHANNELS or depth not in (1, 2, 4, 8, 16):
        raise FormatError(f"unsupported PNG (bit depth {depth}, colour type {colour_type})")
    channels = _CHANNELS[colour_type]
    passes = _ADAM7 if interlace else ((0, 0, 1, 1),)
    needed = 0                               # what the filtered rows of every pass add up to
    for x0, y0, dx, dy in passes:
        pw, ph = max(0, (width - x0 + dx - 1) // dx), max(0, (height - y0 + dy - 1) // dy)
        needed += ph * (1 + (pw * channels * depth + 7) // 8) if pw else 0
    raw = inflate(idat, needed)
    if len(raw) < needed:
        raise FormatError("the image data is cut short")
    out = Image.blank(width, height)
    pos = 0
    grey_scale = 255 // ((1 << depth) - 1) if colour_type in (0, 4) and depth < 8 else 1
    key = None
    if trns is not None and colour_type == 0 and len(trns) >= 2:
        key = struct.unpack(">H", trns[:2])[0]
    elif trns is not None and colour_type == 2 and len(trns) >= 6:
        key = struct.unpack(">HHH", trns[:6])
    for x0, y0, dx, dy in passes:
        pw = (width - x0 + dx - 1) // dx if width > x0 else 0
        ph = (height - y0 + dy - 1) // dy if height > y0 else 0
        if pw == 0 or ph == 0:
            continue
        rows, pos = _unfilter(raw, pos, pw, ph, depth, channels)
        for j, line in enumerate(rows):
            s = _samples(line, pw, depth, channels)
            y = y0 + j * dy
            for i in range(pw):
                x = x0 + i * dx
                k = 4 * (y * width + x)
                c = s[i * channels:(i + 1) * channels]
                if colour_type == 3:
                    idx = c[0]
                    rgb = palette[idx] if idx < len(palette) else (0, 0, 0)
                    a = trns[idx] if trns is not None and idx < len(trns) else 255
                    out.rgba[k:k + 4] = bytes((rgb[0], rgb[1], rgb[2], a))
                elif colour_type == 0:
                    v = c[0] * grey_scale
                    a = 0 if key is not None and _raw_sample(line, i, depth, channels, 0) == key else 255
                    out.rgba[k:k + 4] = bytes((v, v, v, a))
                elif colour_type == 4:
                    v = c[0] * grey_scale
                    out.rgba[k:k + 4] = bytes((v, v, v, c[1]))
                elif colour_type == 2:
                    a = 255
                    if key is not None and tuple(_raw_sample(line, i, depth, channels, ch) for ch in range(3)) == key:
                        a = 0
                    out.rgba[k:k + 4] = bytes((c[0], c[1], c[2], a))
                else:
                    out.rgba[k:k + 4] = bytes(c)
    return out


def _raw_sample(line, i, depth, channels, ch):
    """A sample at full precision, for comparing with a tRNS key."""
    n = i * channels + ch
    if depth == 16:
        return (line[2 * n] << 8) | line[2 * n + 1]
    if depth == 8:
        return line[n]
    per_byte = 8 // depth
    return (line[n // per_byte] >> (8 - depth * (n % per_byte + 1))) & ((1 << depth) - 1)


def read(data, key_green=False):
    """A PNG or GIF file as an Image. key_green also makes V-Chat's pure green transparent."""
    data = bytes(data)
    if data[:8] == png8.SIGNATURE:
        img = read_png(data)
        if key_green:
            for i in range(0, len(img.rgba), 4):
                if img.rgba[i:i + 3] == b"\x00\xff\x00":
                    img.rgba[i + 3] = 0
        return img
    if data[:6] in (b"GIF87a", b"GIF89a"):
        g = gif.read(data)
        return from_indexed(g, g.transparent, key_green)
    raise FormatError("not a PNG or GIF file")


def load(path, key_green=False):
    with open(path, "rb") as f:
        return read(f.read(), key_green)


# ---- writing --------------------------------------------------------------------------------------

def to_png(img: Image, alpha=None) -> bytes:
    """RGBA (or RGB when every pixel is opaque, or when alpha is False) PNG bytes."""
    if alpha is None:
        alpha = any(img.rgba[i] != 255 for i in range(3, len(img.rgba), 4))
    rows = bytearray()
    if alpha:
        for y in range(img.height):
            rows.append(0)
            rows += img.rgba[4 * y * img.width:4 * (y + 1) * img.width]
    else:
        rgb = bytearray(len(img.rgba) * 3 // 4)
        rgb[0::3] = img.rgba[0::4]
        rgb[1::3] = img.rgba[1::4]
        rgb[2::3] = img.rgba[2::4]
        for y in range(img.height):
            rows.append(0)
            rows += rgb[3 * y * img.width:3 * (y + 1) * img.width]
    out = png8.SIGNATURE
    out += png8._chunk(b"IHDR", struct.pack(">IIBBBBB", img.width, img.height, 8, 6 if alpha else 2, 0, 0, 0))
    out += png8._chunk(b"IDAT", zlib.compress(bytes(rows), 6))
    out += png8._chunk(b"IEND", b"")
    return out


def save_png(img: Image, path, alpha=None):
    with open(path, "wb") as f:
        f.write(to_png(img, alpha))
