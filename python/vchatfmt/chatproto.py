"""V-Chat 2.0's messages on IRC: avatar places, avatars and gestures.

Everything travels in ordinary IRC messages to the channel, or to one member:

- Chat is PRIVMSG text.
- Gestures are CTCP ACTIONs with fixed words ("/me waves"); every V-Chat client that
  sees one plays that gesture on the sender's avatar (vchat20.exe 0x0040f064, word
  table at 0x0046fe88).
- Places and avatars are CTCP "X-VCHAT" messages carrying binary data
  (built at 0x004184cc and 0x004186d0, read at 0x0041895a).

Every X-VCHAT message starts with four bytes: its type, the protocol version (1),
the letter U, and a checksum: the low byte of the sum of all the message's bytes,
counted with this byte as 0. The client ignores messages whose version is ten or
more away from its own.

- Type 0, a place (17 bytes): x, y and z as f32, then a heading byte. The heading
  turns 2 pi / 256 a step from east toward north (0 east, 64 north, 128 west, 192
  south); the client makes the direction (cos, 0, sin) from it (0x004336c8).
- Type 1, a public avatar: a u32 (the sender's IPv4 address from gethostbyname, in
  network order; 0 is fine), the avatar's file name and a 0 byte, then a u16.
- Type 2, a private avatar: the same, scrambled with a keystream seeded from the
  sender's nickname and the channel. Not written here.

Binary data is CTCP-quoted twice before it goes out (chatwrap.dll 0x10009170 and
0x100091c0): first 0x01 becomes backslash a and backslash becomes two backslashes;
then NUL, LF, CR and 0x10 become 0x10 followed by 0, n, r or 0x10.
"""
import math
import struct
from dataclasses import dataclass
from typing import Optional

VERSION = 1
PLACE, PUBLIC_AVATAR, PRIVATE_AVATAR = 0, 1, 2
CTCP_TAG = "X-VCHAT"

# The chat actions the client turns into gestures, in its own order.
GESTURE_ACTIONS = ("waves", "smiles", "flirts", "shrugs", "looks sad", "is angry", "does something silly")
GESTURE_NAMES = {"wave": "waves", "happy": "smiles", "smile": "smiles", "flirt": "flirts", "shrug": "shrugs",
                 "sad": "looks sad", "angry": "is angry", "silly": "does something silly"}


@dataclass
class Place:
    x: float
    y: float
    z: float
    heading: int = 64            # 0 east, 64 north, 128 west, 192 south

    @property
    def bearing(self):
        """The heading as a compass bearing: 0 north, 90 east."""
        return (90.0 - self.heading * 360.0 / 256.0) % 360.0


@dataclass
class AvatarNote:
    file: str
    address: int = 0
    extra: int = 0
    private: bool = False


def heading_from_bearing(bearing):
    """A compass bearing (0 north, 90 east) as V-Chat's heading byte."""
    return int(round((90.0 - bearing) * 256.0 / 360.0)) % 256


def _checksum(data):
    data = bytearray(data)
    data[3] = 0
    return sum(data) & 0xFF


def _seal(body):
    body = bytearray(body)
    body[3] = _checksum(body)
    return bytes(body)


def encode_place(place: Place) -> bytes:
    return _seal(bytes((PLACE, VERSION, ord("U"), 0)) + struct.pack("<fff", place.x, place.y, place.z)
                 + bytes((place.heading % 256,)))


def encode_avatar(note: AvatarNote) -> bytes:
    if note.private:
        raise ValueError("private avatars are not supported here")
    name = note.file.encode("cp1252")
    if b"\0" in name:
        raise ValueError("an avatar file name cannot hold a NUL")
    return _seal(bytes((PUBLIC_AVATAR, VERSION, ord("U"), 0)) + struct.pack("<I", note.address & 0xFFFFFFFF)
                 + name + b"\0" + struct.pack("<H", note.extra & 0xFFFF))


def decode(data: bytes):
    """A Place or an AvatarNote from an X-VCHAT message's data, or None if V-Chat would ignore it."""
    if len(data) < 4 or data[2] != ord("U") or _checksum(data) != data[3]:
        return None
    if abs(data[1] - VERSION) >= 10:
        return None
    kind = data[0]
    if kind == PLACE:
        if len(data) <= 16:
            return None
        x, y, z = struct.unpack_from("<fff", data, 4)
        if not all(math.isfinite(v) for v in (x, y, z)):
            return None
        return Place(x, y, z, data[16])
    if kind in (PUBLIC_AVATAR, PRIVATE_AVATAR):
        if kind == PRIVATE_AVATAR:
            return AvatarNote("", private=True)
        if len(data) < 9:
            return None
        address, = struct.unpack_from("<I", data, 4)
        end = data.find(b"\0", 8)
        if end < 0:
            return None
        extra = struct.unpack_from("<H", data, end + 1)[0] if len(data) >= end + 3 else 0
        return AvatarNote(data[8:end].decode("cp1252", "replace"), address, extra)
    return None


# ---- CTCP ----------------------------------------------------------------------------------------------

def quote(data: bytes) -> bytes:
    """CTCP-level, then low-level quoting, as chatwrap.dll does it."""
    data = data.replace(b"\\", b"\\\\").replace(b"\x01", b"\\a")
    out = bytearray()
    for b in data:
        if b == 0:
            out += b"\x100"
        elif b == 10:
            out += b"\x10n"
        elif b == 13:
            out += b"\x10r"
        elif b == 0x10:
            out += b"\x10\x10"
        else:
            out.append(b)
    return bytes(out)


def unquote(data: bytes) -> bytes:
    """Undoes quote(): low-level first, then CTCP-level."""
    low = bytearray()
    i = 0
    while i < len(data):
        b = data[i]
        if b == 0x10 and i + 1 < len(data):
            nxt = data[i + 1]
            low.append({ord("0"): 0, ord("n"): 10, ord("r"): 13, 0x10: 0x10}.get(nxt, nxt))
            i += 2
        else:
            low.append(b)
            i += 1
    out = bytearray()
    i = 0
    while i < len(low):
        b = low[i]
        if b == ord("\\") and i + 1 < len(low):
            nxt = low[i + 1]
            out.append(1 if nxt == ord("a") else nxt)
            i += 2
        else:
            out.append(b)
            i += 1
    return bytes(out)


def ctcp(tag: str, data: bytes = b"") -> bytes:
    """A whole CTCP payload, delimiters included, ready for a PRIVMSG."""
    body = tag.encode("ascii") + ((b" " + data) if data else b"")
    return b"\x01" + quote(body) + b"\x01"


def split_ctcp(text: bytes):
    """(tag, data) if a PRIVMSG text is one CTCP message, else None."""
    if len(text) < 2 or text[:1] != b"\x01":
        return None
    inner = text[1:-1] if text.endswith(b"\x01") else text[1:]
    inner = unquote(inner)
    tag, _, data = inner.partition(b" ")
    return tag.decode("ascii", "replace").upper(), data


def gesture_action(name: str) -> Optional[str]:
    """The chat action for a gesture name ("wave", "smiles", "sad", ...), or None."""
    low = name.strip().lower()
    if low in GESTURE_ACTIONS:
        return low
    return GESTURE_NAMES.get(low)
