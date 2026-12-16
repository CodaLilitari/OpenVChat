"""V-Chat avatars: twenty 128 x 128 frames in one 8-bit palette PNG.

    av = avatar.load("Duggan.png")                  # or a .vwp, with password=
    print(av.problems())                            # [] if V-Chat will take it
    happy = av.frame(avatar.HAPPY)
    avatar.save_png(av, "copy.png")
    avatar.save_vwp(av, "private.vwp", "secret")

The frame order, the transparent colour and the gesture timings are described
in docs/formats.md.
"""
from dataclasses import dataclass
from typing import List, Optional, Tuple

from . import png8, vwp
from ._binary import FormatError
from .png8 import IndexedImage

FRAME_SIZE = 128
FRAME_COUNT = 20
WIDTH = FRAME_SIZE
HEIGHT = FRAME_SIZE * FRAME_COUNT
TRANSPARENT = (0, 255, 0)

FRAMES = ("Front", "Back", "Idle A", "Idle B", "Happy", "Wave A", "Wave B", "Sad", "Angry", "Shrug",
          "Flirt A", "Flirt B", "Silly 1 A", "Silly 1 B", "Silly 2 A", "Silly 2 B",
          "Silly 3 A", "Silly 3 B", "Silly 4 A", "Silly 4 B")
(FRONT, BACK, IDLE_A, IDLE_B, HAPPY, WAVE_A, WAVE_B, SAD, ANGRY, SHRUG, FLIRT_A, FLIRT_B,
 SILLY_1A, SILLY_1B, SILLY_2A, SILLY_2B, SILLY_3A, SILLY_3B, SILLY_4A, SILLY_4B) = range(FRAME_COUNT)

# Where Avatar Wizard's editor shows each frame of the file (its table at 0x00413068).
EDITOR_SLOT = (0, 1, 2, 3, 4, 8, 9, 5, 6, 7, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19)


@dataclass(frozen=True)
class Gesture:
    name: str
    steps: Tuple[Tuple[int, int], ...]   # (time in ms, frame shown from then on); ends on the front view

    @property
    def length_ms(self):
        return self.steps[-1][0]

    def frame_at(self, ms):
        """The frame on screen this many milliseconds into the gesture."""
        frame = FRONT
        for start, f in self.steps:
            if ms >= start:
                frame = f
        return frame


def _alternate(a, b, every, until):
    steps = [(1, a)]
    t, current = every, b
    while t < until:
        steps.append((t, current))
        current = a if current == b else b
        t += every
    steps.append((until, FRONT))
    return tuple(steps)


# The twelve gestures as V-Chat 2.0 and Avatar Wizard time them.
GESTURES = (
    Gesture("Idle A", ((1, IDLE_A), (1000, FRONT))),
    Gesture("Idle B", ((1, IDLE_B), (500, FRONT))),
    Gesture("Happy", ((1, HAPPY), (4000, FRONT))),
    Gesture("Wave", _alternate(WAVE_A, WAVE_B, 500, 2000)),
    Gesture("Sad", ((1, SAD), (5000, FRONT))),
    Gesture("Angry", ((1, ANGRY), (5000, FRONT))),
    Gesture("Shrug", ((1, SHRUG), (2000, FRONT))),
    Gesture("Flirt", ((1, FLIRT_A), (500, FLIRT_B), (3500, FRONT))),
    Gesture("Silly 1", ((1, SILLY_1A), (500, SILLY_1B), (3500, FRONT))),
    Gesture("Silly 2", _alternate(SILLY_2A, SILLY_2B, 125, 2000)),
    Gesture("Silly 3", _alternate(SILLY_3A, SILLY_3B, 250, 2000)),
    Gesture("Silly 4", _alternate(SILLY_4A, SILLY_4B, 500, 3000)),
)


def timeline_bytes():
    """The gesture table as the original programs store it: u32 pairs (ms, 19 - frame), each gesture ending in (0, 0)."""
    out = bytearray()
    for gesture in GESTURES:
        for ms, frame in gesture.steps:
            out += ms.to_bytes(4, "little") + (19 - frame).to_bytes(4, "little")
        out += bytes(8)
    return bytes(out)


@dataclass
class Avatar:
    image: IndexedImage
    password: Optional[str] = None     # the password, if it came from a private avatar

    def frame(self, n) -> IndexedImage:
        if not 0 <= n < FRAME_COUNT:
            raise IndexError(f"an avatar has frames 0 to {FRAME_COUNT - 1}")
        return self.image.crop(0, n * FRAME_SIZE, FRAME_SIZE, FRAME_SIZE)

    def frames(self) -> List[IndexedImage]:
        return [self.frame(n) for n in range(FRAME_COUNT)]

    def transparent_indices(self):
        return self.image.index_of(TRANSPARENT)

    def problems(self):
        """Reasons V-Chat would not show this avatar properly. Empty when all is well."""
        found = []
        if (self.image.width, self.image.height) != (WIDTH, HEIGHT):
            found.append(f"the image is {self.image.width} x {self.image.height}; an avatar is {WIDTH} x {HEIGHT}")
        if not self.transparent_indices():
            found.append("the palette has no pure green (0, 255, 0), so nothing will be transparent")
        if self.image.alpha is not None:
            found.append("the PNG has a tRNS chunk; V-Chat's own avatars have none, so it is untested")
        return found

    def contact_sheet(self, columns=5) -> IndexedImage:
        """All twenty frames side by side, for looking at."""
        rows = -(-FRAME_COUNT // columns)
        width, height = columns * FRAME_SIZE, rows * FRAME_SIZE
        green = self.transparent_indices()
        fill = green[0] if green else 0
        pixels = bytearray([fill]) * (width * height)
        for n in range(FRAME_COUNT):
            src = self.frame(n)
            x0, y0 = (n % columns) * FRAME_SIZE, (n // columns) * FRAME_SIZE
            for y in range(FRAME_SIZE):
                start = (y0 + y) * width + x0
                pixels[start:start + FRAME_SIZE] = src.row(y)
        return IndexedImage(width, height, pixels, list(self.image.palette))


def from_frames(frames: List[IndexedImage]) -> Avatar:
    """Stacks twenty 128 x 128 frames into an avatar. They must share one palette."""
    if len(frames) != FRAME_COUNT:
        raise FormatError(f"an avatar needs {FRAME_COUNT} frames, not {len(frames)}")
    palette = frames[0].palette
    pixels = bytearray()
    for n, f in enumerate(frames):
        if (f.width, f.height) != (FRAME_SIZE, FRAME_SIZE):
            raise FormatError(f"frame {n} ({FRAMES[n]}) is {f.width} x {f.height}, not {FRAME_SIZE} x {FRAME_SIZE}")
        if list(f.palette) != list(palette):
            raise FormatError(f"frame {n} ({FRAMES[n]}) has a different palette from frame 0")
        pixels += f.pixels
    return Avatar(IndexedImage(WIDTH, HEIGHT, pixels, list(palette)))


def read(data, password=None) -> Avatar:
    """Reads a public (.png) or private (.vwp) avatar from bytes."""
    data = bytes(data)
    if data[:8] == png8.SIGNATURE:
        return Avatar(png8.read(data))
    png, stored = vwp.decode(data, password)
    return Avatar(png8.read(png), stored)


def load(path, password=None) -> Avatar:
    with open(path, "rb") as f:
        return read(f.read(), password)


def to_png(av: Avatar) -> bytes:
    return png8.write(av.image, dpi=72)


def save_png(av: Avatar, path):
    with open(path, "wb") as f:
        f.write(to_png(av))


def to_vwp(av: Avatar, password, key=None) -> bytes:
    return vwp.encode(to_png(av), password, key)


def save_vwp(av: Avatar, path, password, key=None):
    with open(path, "wb") as f:
        f.write(to_vwp(av, password, key))
