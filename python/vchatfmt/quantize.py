"""Reducing full-colour pictures to the 8-bit palettes V-Chat uses.

Pure Python. Median cut picks the palette, and every colour goes to the average of
its own box, so no nearest-colour search is needed.

    indexed = quantize.to_indexed(pic)               # pure green where pic is see-through
    pal = quantize.world_palette(colour_counts)      # 256 colours for world.pal
"""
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


def world_palette(counts):
    """A 256-colour world palette: Windows' static colours at both ends, 236 picked from the textures."""
    counts = {c: n for c, n in counts.items() if c != GREEN}
    picked = sorted(counts) if len(counts) <= 236 else median_cut(counts, 236)[0]
    picked = [c for c in picked if c != GREEN]
    while len(picked) < 236:
        v = len(picked) * 255 // 235
        picked.append((v, v, v))
    return STATIC_LOW + picked[:236] + STATIC_HIGH
