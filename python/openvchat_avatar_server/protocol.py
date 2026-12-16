"""Wire-exact V-Chat 2.0 avatar publish protocol primitives.

Derived from vchat20.exe 2.0.0.220 (0x00417781..0x00417e47, 0x00427adf, 0x004285e3).
Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
"""

from __future__ import annotations

import enum
import struct
from typing import Dict, List, Optional, Tuple


class Result(enum.IntEnum):
    """Server Result=<code> values parsed by vchat20.exe at 0x004285e3."""

    BAD_COOKIE = 0        # Followed by Cookie=<new_cookie>
    UPLOAD_OK = 1         # Followed by UploadSignature=<i32>, UploadTo=<ftp url>
    INVALID_NAME = 2      # File name rejected
    PUB_EXISTS = 3        # Publisher already exists; followed by Cookie=<new_cookie>
    BAD_PASSWORD = 4      # Publisher password mismatch; followed by Cookie=<new_cookie>
    SERVER_MESSAGE = 5    # Followed by single-line error message
    INIT_OK = 6           # Followed by Cookie, ServerType, IsStaging, banner count + lines
    COMPLETE_OK = 7       # Upload complete (e.g. staged for review; no AvailableURL)
    FILE_EXISTS = 8       # File already exists and Replace=0
    AVAILABLE = 9         # Followed by AvailableURL=<url>
    ALREADY_PUBLISHED = 10  # Optional AvailableURL=<url>
    SERVER_FULL = 11      # Quota / disk full
    EXTENDED = 12         # Extended server response


# Exact 60-character safe set at 0x00470230 in vchat20.exe 2.0.0.220.
# Note that 'E', 'Z', and 'z' are deliberately excluded so 'E' is the escape prefix.
SAFE_CHARS = frozenset(
    b"0123456789ABCDFGHIJKLMNOPQRSTUVWXY`abcdefghijklmnopqrstuvwxy"
)


def _to_i32(value: int) -> int:
    value &= 0xFFFFFFFF
    return value - 0x100000000 if value >= 0x80000000 else value


def lcg_step(state: int) -> int:
    """One step of vchat20.exe's avatar-publish LCG (0x00417856)."""
    return (state * 0x41C64E6D + 0x3039) & 0xFFFFFFFF


def lcg_seed(key: bytes) -> int:
    """Seed vchat20.exe's avatar-publish LCG from key bytes (0x0041786c)."""
    state = 0x45A353BA
    for b in key:
        sb = b - 256 if b >= 128 else b  # movsx esi, byte ptr [ecx]
        state = (state + sb) & 0xFFFFFFFF
        state = ((state << 7) | (state >> 25)) & 0xFFFFFFFF  # ROL32 by 7
    return lcg_step(state)


def scramble_bytes(data: bytes, key: bytes) -> bytes:
    """Symmetric XOR stream cipher used for Pwd= (0x004178a1)."""
    state = lcg_seed(key)
    out = bytearray(len(data))
    for i, b in enumerate(data):
        state = lcg_step(state)
        out[i] = b ^ (state & 0xFF)
    return bytes(out)


def ehex_encode(data: bytes) -> str:
    """Encode arbitrary bytes with vchat20.exe's 'E'+hex encoder (0x00417d44)."""
    out: List[str] = []
    for b in data:
        if b <= 0x7F and b in SAFE_CHARS:
            out.append(chr(b))
        else:
            out.append(f"E{b:02x}")
    return "".join(out)


def ehex_decode(text: str) -> bytes:
    """Inverse of ehex_encode (tolerating uppercase/lowercase hex after 'E')."""
    out = bytearray()
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == "E":
            if i + 2 >= n:
                raise ValueError("truncated E-hex escape sequence")
            out.append(int(text[i + 1 : i + 3], 16))
            i += 3
        else:
            code = ord(ch)
            if code > 0xFF:
                raise ValueError(f"non-byte character in E-hex stream: {ch!r}")
            out.append(code)
            i += 1
    return bytes(out)


def compute_upload_signature(challenge: int) -> int:
    """Compute UploadSignature response (0x00417781) from server's 32-bit challenge."""
    key = struct.pack("<I", challenge & 0xFFFFFFFF)
    state = lcg_seed(key)
    for _ in range(4):
        state = lcg_step(state)
    return _to_i32(state)


def scramble_password(password: str, cookie: int) -> str:
    """Encode password for &Pwd= using the 4-byte little-endian cookie (0x004177a9)."""
    raw = password.encode("cp1252", errors="replace")
    key = struct.pack("<I", cookie & 0xFFFFFFFF)
    return ehex_encode(scramble_bytes(raw, key))


def unscramble_password(encoded_pwd: str, cookie: int) -> str:
    """Recover plaintext password from &Pwd= given the session's 32-bit cookie."""
    scrambled = ehex_decode(encoded_pwd)
    key = struct.pack("<I", cookie & 0xFFFFFFFF)
    plain = scramble_bytes(scrambled, key)
    return plain.decode("cp1252", errors="replace")


def format_response(result: Result, lines: Optional[List[str]] = None) -> bytes:
    """Format a V-Chat 2.0 FILE SERVER RESPONSE plain-text reply."""
    body = ["FILE SERVER RESPONSE", f"Result={int(result)}"]
    if lines:
        body.extend(lines)
    return ("\r\n".join(body) + "\r\n").encode("ascii")


def parse_response(raw: bytes) -> Tuple[Result, Dict[str, str], List[str]]:
    """Parse a V-Chat 2.0 FILE SERVER RESPONSE reply for clients and tests."""
    text = raw.decode("cp1252", errors="replace")
    all_lines = [ln.rstrip("\r") for ln in text.splitlines()]
    start = -1
    for i, ln in enumerate(all_lines):
        if ln == "FILE SERVER RESPONSE":
            start = i + 1
            break
    if start < 0 or start >= len(all_lines):
        raise ValueError("missing FILE SERVER RESPONSE marker")
    if not all_lines[start].startswith("Result="):
        raise ValueError(f"missing Result= line: {all_lines[start]!r}")
    res = Result(int(all_lines[start].split("=", 1)[1]))
    kv: Dict[str, str] = {}
    extra: List[str] = []
    for ln in all_lines[start + 1 :]:
        if "=" in ln and ln.split("=", 1)[0] in {
            "Cookie",
            "ServerType",
            "IsStaging",
            "UploadSignature",
            "UploadTo",
            "AvailableURL",
        }:
            k, v = ln.split("=", 1)
            kv[k] = v
        else:
            extra.append(ln)
    return res, kv, extra
