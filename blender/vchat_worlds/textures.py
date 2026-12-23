"""Textures between V-Chat's world folders and Blender images.

V-Chat keys transparency on pure green. Going into Blender, green becomes
alpha 0; coming out, alpha under one half becomes green. Images leave Blender
as 8-bit palette GIF or PNG, the forms V-Chat's loader reads, with sides that
are powers of two as Direct3D Retained Mode expects.
"""
import os

import numpy as np

from .vchatfmt import gif, png8, quantize as vquantize
from .vchatfmt.png8 import IndexedImage

GREEN = (0, 255, 0)
EXTENSIONS = (".gif", ".png", ".bmp", ".jpg")

# Windows' twenty static colours, which V-Chat's world palettes keep at both ends.
STATIC_LOW = [(0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0), (0, 0, 128), (128, 0, 128), (0, 128, 128),
              (192, 192, 192), (192, 220, 192), (166, 202, 240)]
STATIC_HIGH = [(255, 251, 240), (160, 160, 164), (128, 128, 128), (255, 0, 0), (0, 255, 0), (255, 255, 0),
               (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255)]


def to_linear(rgb):
    """V-Chat's colours are display (sRGB) values; Blender's material and light colours are linear."""
    return tuple(c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4 for c in rgb[:3])


def to_srgb(rgb):
    return tuple(c * 12.92 if c <= 0.0031308 else 1.055 * c ** (1 / 2.4) - 0.055 for c in (max(0.0, x) for x in rgb[:3]))


def find(name, folders):
    """A texture file by name, ignoring case; failing that, any file with its base name, as the client does."""
    want = name.lower()
    base = os.path.splitext(want)[0]
    for exact in (True, False):
        for folder in folders:
            if not os.path.isdir(folder):
                continue
            for entry in os.listdir(folder):
                low = entry.lower()
                if (exact and low == want) or (not exact and os.path.splitext(low)[0] == base
                                               and os.path.splitext(low)[1] in EXTENSIONS):
                    return os.path.join(folder, entry)
    return None


def _from_indexed(img, transparent=None):
    # V-Chat makes one colour transparent: a GIF's transparency entry if it has one (vcgfx20.dll's GIF
    # loader, 0x110027fd), else pure green when a pixel uses it (0x11003954). Direct3D keys the colour,
    # so every palette entry holding it is transparent.
    key = GREEN
    if transparent is not None and transparent < len(img.palette):
        key = tuple(img.palette[transparent])
    pal = np.zeros((256, 4), np.uint8)
    for i, c in enumerate(img.palette[:256]):
        pal[i, :3] = c
        pal[i, 3] = 0 if tuple(c) == key else 255
    idx = np.frombuffer(bytes(img.pixels), np.uint8).reshape(img.height, img.width)
    return pal[idx]


def read_file(path):
    """A texture file as RGBA, top row first, with V-Chat's green made transparent. None if unreadable."""
    with open(path, "rb") as f:
        data = f.read()
    try:
        if data[:6] in (b"GIF87a", b"GIF89a"):
            g = gif.read(data)
            return _from_indexed(g, g.transparent)
        if data[:8] == png8.SIGNATURE:
            return _from_indexed(png8.read(data))
    except Exception:
        pass
    return None


def from_blender(image):
    """A Blender image's pixels as RGBA bytes, top row first."""
    w, h = image.size
    buf = np.empty(w * h * 4, np.float32)
    image.pixels.foreach_get(buf)
    rgba = (np.clip(buf, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8).reshape(h, w, 4)
    return rgba[::-1].copy()


def key_green(rgba):
    green = (rgba[..., 0] == 0) & (rgba[..., 1] == 255) & (rgba[..., 2] == 0)
    rgba[green, 3] = 0
    return rgba


def to_blender(name, rgba):
    """A new Blender image holding these pixels, packed into the .blend file."""
    import bpy
    h, w = rgba.shape[:2]
    image = bpy.data.images.new(name, w, h, alpha=True)
    image.pixels.foreach_set((rgba[::-1].astype(np.float32) / 255.0).ravel())
    image.pack()
    return image


def power_of_two(n, limit):
    p = 1
    while p * 2 <= min(n, limit):
        p *= 2
    if p < min(n, limit) and p * 2 <= limit and (n - p) > (p * 2 - n):
        p *= 2
    return max(p, 1)


def resize(rgba, width, height):
    """Bilinear resampling, with box averaging when shrinking, on premultiplied colour."""
    h, w = rgba.shape[:2]
    if (w, h) == (width, height):
        return rgba
    src = rgba.astype(np.float32)
    src[..., :3] *= src[..., 3:4] / 255.0
    fy, fx = h / height, w / width
    if fy >= 2 or fx >= 2:                      # shrink by whole factors first
        ky, kx = max(1, int(fy)), max(1, int(fx))
        hh, ww = (h // ky) * ky, (w // kx) * kx
        src = src[:hh, :ww].reshape(hh // ky, ky, ww // kx, kx, 4).mean(axis=(1, 3))
        h, w = src.shape[:2]
    ys = (np.arange(height) + 0.5) * h / height - 0.5
    xs = (np.arange(width) + 0.5) * w / width - 0.5
    y0 = np.clip(np.floor(ys).astype(int), 0, h - 1)
    x0 = np.clip(np.floor(xs).astype(int), 0, w - 1)
    y1, x1 = np.clip(y0 + 1, 0, h - 1), np.clip(x0 + 1, 0, w - 1)
    wy = np.clip(ys - y0, 0, 1)[:, None, None]
    wx = np.clip(xs - x0, 0, 1)[None, :, None]
    top = src[y0][:, x0] * (1 - wx) + src[y0][:, x1] * wx
    bottom = src[y1][:, x0] * (1 - wx) + src[y1][:, x1] * wx
    out = top * (1 - wy) + bottom * wy
    alpha = out[..., 3:4]
    out[..., :3] = np.where(alpha > 0, out[..., :3] * 255.0 / np.maximum(alpha, 1e-6), 0)
    return np.clip(out + 0.5, 0, 255).astype(np.uint8)


def median_cut(colours, counts, n):
    """Picks n colours for weighted colours; colours is (k, 3), counts is (k,)."""
    colours = colours.astype(np.int64)
    counts = counts.astype(np.float64)

    def stats(idx):
        c = colours[idx]
        span = c.max(axis=0) - c.min(axis=0)
        axis = int(span.argmax())
        return span[axis] * np.sqrt(counts[idx].sum()), axis

    boxes = [np.arange(len(colours))]
    scores = [stats(boxes[0])]
    while len(boxes) < n:
        best = max((i for i in range(len(boxes)) if len(boxes[i]) > 1), key=lambda i: scores[i][0], default=None)
        if best is None or scores[best][0] == 0:
            break
        idx = boxes[best]
        idx = idx[np.argsort(colours[idx, scores[best][1]], kind="stable")]
        cum = np.cumsum(counts[idx])
        cut = int(np.clip(np.searchsorted(cum, cum[-1] / 2.0) + 1, 1, len(idx) - 1))
        halves = [idx[:cut], idx[cut:]]
        boxes[best:best + 1] = halves
        scores[best:best + 1] = [stats(h) for h in halves]
    return [tuple(int(round(v)) for v in (colours[b] * counts[b, None]).sum(axis=0) / counts[b].sum()) for b in boxes]


def nearest(colours, palette):
    """For each colour, the index of the closest palette entry."""
    pal = np.array(palette, np.int64)
    out = np.empty(len(colours), np.int64)
    weights = np.array([3, 4, 2], np.int64)
    for start in range(0, len(colours), 4096):
        chunk = colours[start:start + 4096].astype(np.int64)
        d = (((chunk[:, None, :] - pal[None, :, :]) ** 2) * weights).sum(axis=2)
        out[start:start + 4096] = d.argmin(axis=1)
    return out


def quantize(rgba, max_colours=255):
    """An RGBA image as an 8-bit palette image; pixels under half alpha become V-Chat's green."""
    h, w = rgba.shape[:2]
    flat = rgba.reshape(-1, 4)
    opaque = flat[:, 3] >= 128
    packed = (flat[:, 0].astype(np.int64) << 16) | (flat[:, 1].astype(np.int64) << 8) | flat[:, 2]
    unique, inverse, counts = np.unique(packed[opaque], return_inverse=True, return_counts=True)
    colours = np.stack([(unique >> 16) & 255, (unique >> 8) & 255, unique & 255], axis=1)
    if len(unique) <= max_colours:
        palette = [tuple(int(v) for v in c) for c in colours]
        mapping = np.arange(len(unique))
    else:
        palette = median_cut(colours, counts, max_colours)
        mapping = nearest(colours, palette)
    indices = np.zeros(h * w, np.uint8)
    indices[opaque] = mapping[inverse]
    if (~opaque).any() or not palette:
        if GREEN in palette:
            green = palette.index(GREEN)
        else:
            green = len(palette)
            palette.append(GREEN)
        indices[~opaque] = green
    return IndexedImage(w, h, bytearray(indices.tobytes()), palette)


def world_palette(colour_counts, plain=()):
    """A 256-colour world palette: Windows' static colours at both ends, the colours of surfaces
    without a texture, and the rest of the 236 between picked from the textures."""
    plain = vquantize.kept(plain)
    room = 236 - len(plain)
    if colour_counts:
        packed = np.array(list(colour_counts.keys()), np.int64)
        counts = np.array(list(colour_counts.values()), np.float64)
        colours = np.stack([(packed >> 16) & 255, (packed >> 8) & 255, packed & 255], axis=1)
        picked = median_cut(colours, counts, room) if len(packed) > room else [tuple(int(v) for v in c) for c in colours]
    else:
        picked = []
    picked = plain + [c for c in picked if c != GREEN and c not in plain]
    while len(picked) < 236:
        v = len(picked) * 255 // 235
        picked.append((v, v, v))
    return STATIC_LOW + picked[:236] + STATIC_HIGH


def count_colours(rgba, into):
    flat = rgba.reshape(-1, 4)
    flat = flat[flat[:, 3] >= 128]
    packed = (flat[:, 0].astype(np.int64) << 16) | (flat[:, 1].astype(np.int64) << 8) | flat[:, 2]
    unique, counts = np.unique(packed, return_counts=True)
    for k, n in zip(unique.tolist(), counts.tolist()):
        into[k] = into.get(k, 0) + n
