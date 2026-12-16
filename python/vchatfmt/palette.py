"""World palettes (world.pal): Microsoft RIFF palette files.

V-Chat's client is strict: it accepts only a file whose RIFF header is followed
directly by the "data" chunk, with palette version 0x300 and exactly 256
entries. It leaves the first and last ten entries to Windows' system colours.
"""
import struct
from dataclasses import dataclass, field
from typing import List, Optional, Tuple

from ._binary import FormatError

ENTRIES = 256
VERSION = 0x300
SYSTEM_COLOURS = 10          # at each end of the palette


@dataclass
class Palette:
    colours: List[Tuple[int, int, int]] = field(default_factory=list)
    flags: List[int] = field(default_factory=list)   # the fourth byte of each entry, usually 0
    data_extra: bytes = b""    # bytes inside the data chunk after the 256 entries
    trailing: bytes = b""      # anything after the data chunk; some palette editors add chunks there
    riff_size: Optional[int] = None   # only when a file's RIFF header gives a size of its own

    def index_of(self, rgb):
        return [i for i, c in enumerate(self.colours) if tuple(c) == tuple(rgb)]

    def to_bytes(self):
        if len(self.colours) != ENTRIES:
            raise FormatError(f"V-Chat needs exactly {ENTRIES} colours, not {len(self.colours)}")
        flags = self.flags or [0] * ENTRIES
        body = struct.pack("<HH", VERSION, ENTRIES) + b"".join(
            bytes((r, g, b, f)) for (r, g, b), f in zip(self.colours, flags)) + self.data_extra
        chunk = b"data" + struct.pack("<I", len(body)) + body + self.trailing
        size = 4 + len(chunk) if self.riff_size is None else self.riff_size
        return b"RIFF" + struct.pack("<I", size) + b"PAL " + chunk

    def save(self, path):
        with open(path, "wb") as f:
            f.write(self.to_bytes())


def client_problem(data):
    """Why V-Chat's client would reject this file as a world palette, or None if it would take it."""
    data = bytes(data)
    if len(data) < 24 or data[:4] != b"RIFF" or data[8:12] != b"PAL " or data[12:16] != b"data":
        return "not a RIFF palette with its data chunk first"
    version, count = struct.unpack_from("<HH", data, 20)
    if version != VERSION:
        return f"palette version {version:#x}; V-Chat needs {VERSION:#x}"
    if count != ENTRIES:
        return f"{count} entries; V-Chat needs exactly {ENTRIES}"
    if len(data) < 24 + 4 * ENTRIES:
        return "the file is cut short"
    return None


def read(data) -> Palette:
    problem = client_problem(data)
    if problem:
        raise FormatError(problem)
    data = bytes(data)
    entries = [tuple(data[24 + 4 * i:28 + 4 * i]) for i in range(ENTRIES)]
    chunk_end = 20 + struct.unpack_from("<I", data, 16)[0]
    entries_end = 24 + 4 * ENTRIES
    pal = Palette([e[:3] for e in entries], [e[3] for e in entries],
                  data_extra=data[entries_end:max(entries_end, chunk_end)],
                  trailing=data[max(entries_end, chunk_end):])
    riff_size = struct.unpack_from("<I", data, 4)[0]
    if riff_size != len(data) - 8:
        pal.riff_size = riff_size
    return pal


def load(path) -> Palette:
    with open(path, "rb") as f:
        return read(f.read())
