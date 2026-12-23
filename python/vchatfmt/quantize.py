"""Reducing full-colour pictures to the 8-bit palettes V-Chat uses.

Pure Python. Median cut picks the palette, and every colour goes to the average of
its own box, so no nearest-colour search is needed.

    indexed = quantize.to_indexed(pic)               # pure green where pic is see-through
    pal = quantize.world_palette(colour_counts)      # 256 colours for world.pal
"""
from . import wdb
from .png8 import IndexedImage

GREEN = (0, 255, 0)

# Windows' twenty static colours, which world palettes keep at both ends (green at 250).
STATIC_LOW = [(0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0), (0, 0, 128), (128, 0, 128), (0, 128, 128),
              (192, 192, 192), (192, 220, 192), (166, 202, 240)]
STATIC_HIGH = [(255, 251, 240), (160, 160, 164), (128, 128, 128), (255, 0, 0), (0, 255, 0), (255, 255, 0),
               (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255)]


def count_colours(img, into=None, threshold=128):
    """Counts the opaque pixels of each colour into a dict of (r, g, b) -> count."""
    counts = {} if into is None else into
    data = img.rgba
    for i in range(0, len(data), 4):
        if data[i + 3] >= threshold:
            c = (data[i], data[i + 1], data[i + 2])
            counts[c] = counts.get(c, 0) + 1
    return counts


def median_cut(counts, n):
    """Splits the weighted colours into at most n boxes. Returns (palette, {colour: palette index})."""
    colours = list(counts.items())
    if not colours:
        return [], {}
    boxes = [colours]

    def score(box):
        if len(box) < 2:
            return -1, 0
        spans = [max(c[0][k] for c in box) - min(c[0][k] for c in box) for k in range(3)]
        axis = max(range(3), key=lambda k: spans[k])
        weight = sum(c[1] for c in box)
        return spans[axis] * weight ** 0.5, axis

    scores = [score(boxes[0])]
    while len(boxes) < n:
        best = max(range(len(boxes)), key=lambda i: scores[i][0])
        value, axis = scores[best]
        if value <= 0:
            break
        box = sorted(boxes[best], key=lambda c: c[0][axis])
        total = sum(c[1] for c in box)
        run, cut = 0, 1
        for i, c in enumerate(box):
            run += c[1]
            if run >= total / 2:
                cut = min(max(i + 1, 1), len(box) - 1)
                break
        halves = [box[:cut], box[cut:]]
        boxes[best:best + 1] = halves
        scores[best:best + 1] = [score(h) for h in halves]
    palette, mapping = [], {}
    for i, box in enumerate(boxes):
        weight = sum(c[1] for c in box)
        palette.append(tuple(int(round(sum(c[0][k] * c[1] for c in box) / weight)) for k in range(3)))
        for c, _ in box:
            mapping[c] = i
    return palette, mapping


def to_indexed(img, max_colours=255, threshold=128, transparent=GREEN):
    """An Image as an 8-bit palette image. Pixels under the alpha threshold become the transparent colour."""
    counts = count_colours(img, threshold=threshold)
    if len(counts) <= max_colours:
        palette = sorted(counts)
        mapping = {c: i for i, c in enumerate(palette)}
    else:
        palette, mapping = median_cut(counts, max_colours)
    clear = None
    pixels = bytearray(img.width * img.height)
    data = img.rgba
    for p in range(img.width * img.height):
        i = 4 * p
        if data[i + 3] < threshold:
            if clear is None:
                clear = palette.index(transparent) if transparent in palette else len(palette)
                if clear == len(palette):
                    palette.append(transparent)
            pixels[p] = clear
        else:
            pixels[p] = mapping[(data[i], data[i + 1], data[i + 2])]
    if not palette:
        palette = [transparent]
    return IndexedImage(img.width, img.height, pixels, palette)


def plain_colours(world):
    """The colours in a wdb.World that come from no texture: its background and its surfaces, then
    the darker shades that lights make of them."""
    full, shades = [world.background], []
    for frame, _ in world.walk():
        for mesh in frame.meshes:
            if mesh.colour_source == wdb.COLOUR_FROM_FACE:
                used = {f.surface for f in mesh.faces if f.surface < len(mesh.surfaces)}
                colours = [mesh.surfaces[i].colour for i in sorted(used) if not mesh.surfaces[i].texture]
            else:
                colours = mesh.vertex_colours
            full += colours
            if mesh.quality >= wdb.QUALITY_FLAT:
                shades += colours
    split = [[(c >> 16 & 255, c >> 8 & 255, c & 255) for c in group] for group in (full, shades)]
    dark = [tuple(v * part // 5 for v in c) for part in (4, 3, 2) for c in split[1]]
    return list(dict.fromkeys(split[0] + dark))


def kept(colours):
    """The colours that a world palette has exactly as they are. If they would take more than half
    of its room, the 118 that are closest to them all."""
    there = {*STATIC_LOW, *STATIC_HIGH}
    own = dict.fromkeys((c for c in colours if c not in there), 1)
    return list(own) if len(own) <= 118 else median_cut(own, 118)[0]


def world_palette(counts, plain=()):
    """A 256-colour world palette: Windows' static colours at both ends, the plain colours, and the
    rest of the 236 between picked from the textures."""
    plain = kept(plain)
    counts = {c: n for c, n in counts.items() if c != GREEN and c not in plain}
    room = 236 - len(plain)
    picked = plain + (sorted(counts) if len(counts) <= room else median_cut(counts, room)[0])
    picked = [c for c in picked if c != GREEN]
    while len(picked) < 236:
        v = len(picked) * 255 // 235
        picked.append((v, v, v))
    return STATIC_LOW + picked[:236] + STATIC_HIGH
