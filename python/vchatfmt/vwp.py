"""Private avatars (.vwp): a PNG scrambled and locked with a password.

Avatar Wizard 2.0 writes these files and V-Chat's vchathlp.dll reads them. The
layout is in docs/formats.md. The scrambling keeps an avatar from being copied
casually; it is not encryption, since the key and the password are both stored
in the file.

    data = vwp.encode(png_bytes, "secret")
    png, password = vwp.decode(data)
"""
import random

from . import letters
from ._binary import FormatError

MAGIC = 0x01
KEY_LENGTH = 5
MAX_PASSWORD = 64          # vchathlp.dll rejects longer passwords
_SEED = 0x45A353BA
_MULTIPLIER = 0x41C64E6D
_INCREMENT = 0x3039
_MASK = 0xFFFFFFFF


def _step(state):
    return (state * _MULTIPLIER + _INCREMENT) & _MASK


def keystream(seed):
    """Yields keystream bytes for a seed string (bytes; it ends at the first NUL)."""
    state = _SEED
    for b in seed:
        if b == 0:
            break
        state = (state + (b - 256 if b >= 128 else b)) & _MASK
        state = ((state << 7) | (state >> 25)) & _MASK
    state = _step(state)
    while True:
        state = _step(state)
        yield state & 0xFF


def _xor(data, stream):
    return bytes(b ^ next(stream) for b in data)


def key_signature(key):
    """The 16-bit value vchathlp.dll derives from a key (its exports #1 and #2)."""
    stream = keystream(key)
    next(stream)
    next(stream)
    high = next(stream)
    return (high << 8) | next(stream)


def key_from_tick(tick):
    """The key Avatar Wizard and vchathlp.dll draw when GetTickCount() returns tick.

    Both call srand(GetTickCount()) and then rand() % 254 + 1 five times, with
    the C runtime's rand().
    """
    state = tick & _MASK
    key = bytearray()
    for _ in range(KEY_LENGTH):
        state = (state * 214013 + 2531011) & _MASK
        key.append(((state >> 16) & 0x7FFF) % 254 + 1)
    return bytes(key)


def random_key():
    return bytes(random.SystemRandom().randint(1, 254) for _ in range(KEY_LENGTH))


def _password_bytes(password, allow_spaces=False):
    raw = letters.write(password, read_back=False) if isinstance(password, str) else bytes(password)
    if not 1 <= len(raw) <= MAX_PASSWORD:
        raise FormatError(f"a password must be 1 to {MAX_PASSWORD} characters long")
    if 0 in raw:
        raise FormatError("a password cannot contain a NUL character")
    if b" " in raw and not allow_spaces:
        raise FormatError("Avatar Wizard does not allow spaces in a password")
    return raw


def encode(png, password, key=None, allow_spaces=False):
    """Scrambles a PNG into a private avatar.

    key: five bytes, each 1 to 254; a random one is drawn if it is not given.
    allow_spaces: V-Chat's own code accepts spaces, but Avatar Wizard refuses them.
    """
    secret = _password_bytes(password, allow_spaces)
    key = random_key() if key is None else bytes(key)
    if len(key) != KEY_LENGTH or not all(1 <= b <= 254 for b in key):
        raise FormatError("the key must be five bytes, each from 1 to 254")
    length = len(secret).to_bytes(2, "little")
    block = key + _xor(length + secret, keystream(key))
    total = 1 + len(png) + len(block)
    where = total // 5
    if where - 1 > len(png):
        # The original encoder would read past the end of the image here.
        raise FormatError("the image is too small for the layout; private avatars are meant for whole PNG files")
    stream = keystream(secret + key[4:5])
    head = _xor(png[:where - 1], stream)
    tail = _xor(png[where - 1:], stream)
    return bytes([MAGIC]) + head + block + tail


def _key_block(data):
    if len(data) < 8:
        raise FormatError("too short to be a private avatar")
    if data[0] != MAGIC:
        raise FormatError("not a private avatar: the first byte is not 0x01")
    where = len(data) // 5
    key = bytes(data[where:where + KEY_LENGTH])
    if len(key) < KEY_LENGTH or 0 in key:
        raise FormatError("the key block is damaged")
    stream = keystream(key)
    lo, hi = _xor(data[where + 5:where + 7], stream)
    length = lo | (hi << 8)
    if length > MAX_PASSWORD or where + 7 + length > len(data):
        raise FormatError("the key block is damaged")
    secret = _xor(data[where + 7:where + 7 + length], stream)
    return where, key, secret


def read_password(data):
    """The password stored in a private avatar, as bytes."""
    return _key_block(data)[2]


def signature(data):
    """The 16-bit value vchathlp.dll's export #1 returns for a private avatar."""
    return key_signature(_key_block(data)[1])


def decode(data, password=None):
    """Returns (png, password) from a private avatar.

    If a password is given and does not match the one stored in the file,
    raises FormatError, as V-Chat would refuse it.
    """
    data = bytes(data)
    where, key, secret = _key_block(data)
    if password is not None:
        right = letters.spells(secret, password) if isinstance(password, str) else bytes(password) == secret
        if not right:
            raise FormatError("wrong password")
    stream = keystream(secret + key[4:5])
    end = where + 7 + len(secret)
    png = _xor(data[1:where], stream) + _xor(data[end:], stream)
    return png, letters.read(secret)


def is_private_avatar(data):
    try:
        _key_block(data)
    except FormatError:
        return False
    return True
