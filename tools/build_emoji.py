#!/usr/bin/env python3
"""Build client/assets/emoji.bin: every emoji as a small drawing, with the names people look it up by.

Only needed when a new Unicode version brings new emoji. The drawings are Twemoji's (CC BY 4.0), the
names Emojibase's (MIT, from Unicode's CLDR):

    git clone --depth 1 --branch v17.0.3 https://github.com/jdecked/twemoji
    npm pack emojibase-data@18.0.0 && tar xzf emojibase-data-18.0.0.tgz
    pip install picosvg
    python tools/build_emoji.py --twemoji twemoji --names package --out client/assets/emoji.bin

client/src/emoji.cpp reads the file. It is one zlib stream of the parts below; numbers are LEB128, signed
ones zigzag, and texts are UTF-8 after their length in bytes.

    "OVEM", version 1
    colours    count, then red, green, blue, alpha as bytes
    shapes     count, then commands up to a 0: 1 move, 2 line, 3 quadratic and 4 cubic curve, each with its
               points as steps from the point before, in 1/32 of a unit; a drawing is 36 units wide and high
    drawings   count, then how many layers, and for each its shape and colour, back to front
    sequences  count, then the drawing, flags (1: a sign that is ordinary text unless U+FE0F follows it),
               and the text, with U+FE0F wherever Unicode wants it
    groups     count, then the name
    names      count, in the order of the list, then the group, the sequence, 0 or 5 sequences in the five
               skin tones, its name, its smiley or nothing, :short: names parted by spaces, its names in
               other languages parted by "|", more words to find it by
"""

import argparse
import json
import sys
import zlib
from multiprocessing import Pool
from pathlib import Path

UNITS = 32
GROUPS = {0: "Smileys", 1: "People", 3: "Nature", 4: "Food", 5: "Travel", 6: "Activities", 7: "Objects",
          8: "Symbols", 9: "Flags"}
WORDS_IN = ("ru", "uk")         # besides English
COLOUR_NAMES = {"black": "000", "white": "fff", "red": "f00", "green": "008000", "navy": "000080"}


def number(n):
    out = bytearray()
    while n > 127:
        out.append(n & 127 | 128)
        n >>= 7
    out.append(n)
    return bytes(out)


def signed(n):
    return number(n * 2 if n >= 0 else -n * 2 - 1)


def text(s):
    raw = s.encode("utf-8")
    return number(len(raw)) + raw


def bare(code_points):
    """How a sequence is found: without U+FE0F, which people and programs leave out at will."""
    return tuple(c for c in code_points if c != 0xFE0F)


def from_hex(name):
    return tuple(int(c, 16) for c in name.split("-"))


def draw(path):
    """An SVG as [(colour, opacity, path)], back to front."""
    from picosvg.svg import SVG
    layers = []
    for shape in SVG.parse(str(path)).topicosvg().shapes():
        layers.append((shape.fill.lower(), shape.opacity * shape.fill_opacity,
                       [(c, tuple(a)) for c, a in shape.as_path().as_cmd_seq()]))
    return from_hex(path.stem), layers


def colour(name, opacity):
    digits = COLOUR_NAMES.get(name, name).lstrip("#")
    if len(digits) == 3:
        digits = "".join(d * 2 for d in digits)
    return bytes.fromhex(digits) + bytes([round(opacity * 255)])


def shape(commands):
    out, x, y, start = bytearray(), 0, 0, (0, 0)
    for command, args in commands:
        points = [(round(args[i] * UNITS), round(args[i + 1] * UNITS)) for i in range(0, len(args), 2)]
        if command == "Z":
            x, y = start
            continue
        if command == "M":
            start = points[0]
        elif all(p == (x, y) for p in points):
            continue
        out.append({"M": 1, "L": 2, "Q": 3, "C": 4}[command])
        for px, py in points:
            out += signed(px - x) + signed(py - y)
            x, y = px, py
    return bytes(out) + b"\0"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--twemoji", type=Path, required=True)
    ap.add_argument("--names", type=Path, required=True, help="the unpacked emojibase-data package")
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()

    with Pool() as pool:
        found = dict(pool.imap_unordered(draw, sorted((args.twemoji / "assets/svg").glob("*.svg")), chunksize=32))

    colours, shapes, drawings, by_bare = {}, {}, [], {}
    for sequence in sorted(found):
        layers = []
        for fill, opacity, commands in found[sequence]:
            packed = shape(commands)
            if len(packed) > 1 and opacity > 0:
                layers.append((shapes.setdefault(packed, len(shapes)),
                               colours.setdefault(colour(fill, opacity), len(colours))))
        by_bare[bare(sequence)] = len(drawings)
        drawings.append(number(len(layers)) + b"".join(number(s) + number(c) for s, c in layers))

    def load(name):
        return json.loads((args.names / name).read_text(encoding="utf-8"))

    english = [e for e in load("en/data.json") if bare(from_hex(e["hexcode"])) in by_bare]
    others = [{e["hexcode"]: e for e in load(f"{language}/data.json")} for language in WORDS_IN]
    short = load("en/shortcodes/github.json")

    sequences, order = [], {}

    def add(emoji, plain_text):
        """Its number; emoji without a drawing have none."""
        key = bare(map(ord, emoji))
        if key not in by_bare:
            return None
        if key not in order:
            order[key] = len(sequences)
            sequences.append(number(by_bare[key]) + number(plain_text) + text(emoji))
        return order[key]

    names = []
    for e in sorted((e for e in english if e.get("group") in GROUPS), key=lambda e: e["order"]):
        this = add(e["emoji"], e["type"] == 0)
        tones = {s["tone"]: s["emoji"] for s in e.get("skins", []) if isinstance(s["tone"], int)}
        toned = [add(tones[t], 0) for t in sorted(tones)]
        if len(toned) != 5 or None in toned:
            toned = []
        smiley = e.get("emoticon") or ""
        smiley = smiley if isinstance(smiley, str) else smiley[-1]
        codes = short.get(e["hexcode"], [])
        codes = [codes] if isinstance(codes, str) else codes
        there = [language[e["hexcode"]] for language in others if e["hexcode"] in language]
        labels = "|".join(dict.fromkeys(other["label"].lower() for other in there)).replace("ё", "е")
        words = " ".join(e.get("tags", []) + [w for other in there for w in other.get("tags", [])])
        words = words.lower().replace("ё", "е").split()             # nobody should have to know which it is
        known = set((e["label"].lower() + " " + labels.replace("|", " ")).split())
        words = " ".join(w for w in dict.fromkeys(words) if w not in known)
        names.append(number(sorted(GROUPS).index(e["group"])) + number(this) + number(len(toned)) +
                     b"".join(map(number, toned)) + text(e["label"]) + text(smiley) + text(" ".join(codes)) +
                     text(labels) + text(words))
    # Everything else that has a drawing: couples of two tones, single letters of flags, skin tones.
    for e in english:
        add(e["emoji"], e["type"] == 0)
        for s in e.get("skins", []):
            add(s["emoji"], 0)
    for sequence in sorted(found):
        if sequence != (0xE50A,):                       # Twemoji's own logo
            add("".join(map(chr, sequence)), 0)

    parts = [b"OVEM\1"]
    for part in (list(colours), list(shapes), drawings, sequences, [text(n) for _, n in sorted(GROUPS.items())], names):
        parts += [number(len(part))] + part
    args.out.write_bytes(zlib.compress(b"".join(parts), 9))
    print(f"{args.out}: {args.out.stat().st_size:,} bytes; {len(sequences)} emoji, {len(names)} in the list, "
          f"{len(shapes)} shapes, {len(colours)} colours")
    return 0


if __name__ == "__main__":
    sys.exit(main())
