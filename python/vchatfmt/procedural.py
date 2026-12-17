"""Zero-dependency procedural textures, WAV soundscapes, and 20-frame avatars for OpenVChat.

Pure Python (standard library + vchatfmt.image), Apache-2.0 with the OpenVChat AI
Attribution Addendum. Lets agents and builders generate original V-Chat 2.0 worlds
and expressive 20-frame avatars with no third-party artwork or external libraries.
"""

from __future__ import annotations

import io
import math
import random
import struct
import wave

from . import image


def _clamp_byte(v: float) -> int:
    return 0 if v < 0 else (255 if v > 255 else int(v))


def _parse_hex(color, fallback=(128, 128, 128)):
    if color is None:
        return fallback
    if isinstance(color, (list, tuple)) and len(color) >= 3:
        return (_clamp_byte(color[0]), _clamp_byte(color[1]), _clamp_byte(color[2]))
    if isinstance(color, str):
        s = color.strip().lstrip("#")
        if len(s) == 6:
            return (int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16))
    return fallback


def _lerp_rgb(a, b, t: float):
    t = 0.0 if t < 0.0 else (1.0 if t > 1.0 else t)
    return (
        _clamp_byte(a[0] + (b[0] - a[0]) * t),
        _clamp_byte(a[1] + (b[1] - a[1]) * t),
        _clamp_byte(a[2] + (b[2] - a[2]) * t),
    )


def _hash2(x: int, y: int, seed: int) -> float:
    n = (x * 374761393 + y * 668265263 + seed * 1442695041) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFF) / 65535.0


def _value_noise(u: float, v: float, period: int, seed: int) -> float:
    """Periodic 2D smooth value noise so textures tile seamlessly."""
    fx = (u % 1.0) * period
    fy = (v % 1.0) * period
    x0 = int(math.floor(fx)) % period
    y0 = int(math.floor(fy)) % period
    x1 = (x0 + 1) % period
    y1 = (y0 + 1) % period
    tx = fx - math.floor(fx)
    ty = fy - math.floor(fy)
    tx = tx * tx * (3.0 - 2.0 * tx)
    ty = ty * ty * (3.0 - 2.0 * ty)
    a = _hash2(x0, y0, seed)
    b = _hash2(x1, y0, seed)
    c = _hash2(x0, y1, seed)
    d = _hash2(x1, y1, seed)
    return (a * (1.0 - tx) + b * tx) * (1.0 - ty) + (c * (1.0 - tx) + d * tx) * ty


def _fbm(u: float, v: float, base_period: int, seed: int, octaves: int = 3) -> float:
    total = 0.0
    amp = 0.5
    norm = 0.0
    period = base_period
    for i in range(octaves):
        total += amp * _value_noise(u, v, period, seed + i * 31)
        norm += amp
        amp *= 0.5
        period *= 2
    return total / (norm or 1.0)


# ---------------------------------------------------------------------------
# Procedural tileable textures (single frame or stacked ANIMffpp strip)
# ---------------------------------------------------------------------------

TEXTURE_PATTERNS = (
    "starfield",
    "marble",
    "stone",
    "brass",
    "wood",
    "stained_glass",
    "aurora",
    "portal",
    "plaque",
)


def generate_texture(
    pattern: str,
    width: int = 128,
    height: int = 128,
    colors: dict | None = None,
    frames: int = 1,
    seed: int = 42,
) -> image.Image:
    """Generate a crisp, seamlessly tileable procedural texture (or stacked ANIM strip)."""
    pat = str(pattern).strip().lower()
    if pat not in TEXTURE_PATTERNS:
        raise ValueError(f"unknown texture pattern {pattern!r}; choose from {', '.join(TEXTURE_PATTERNS)}")
    w = max(16, min(512, int(width)))
    h = max(16, min(512, int(height)))
    frames = max(1, min(16, int(frames)))
    colors = colors or {}

    c_primary = _parse_hex(colors.get("primary"), {
        "starfield": (12, 16, 44),
        "marble": (28, 34, 58),
        "stone": (56, 62, 84),
        "brass": (184, 140, 56),
        "wood": (94, 62, 40),
        "stained_glass": (24, 34, 82),
        "aurora": (14, 22, 54),
        "portal": (34, 18, 78),
        "plaque": (26, 30, 54),
    }[pat])
    c_secondary = _parse_hex(colors.get("secondary"), {
        "starfield": (46, 36, 98),
        "marble": (52, 62, 96),
        "stone": (34, 38, 54),
        "brass": (236, 198, 108),
        "wood": (60, 38, 24),
        "stained_glass": (98, 146, 220),
        "aurora": (64, 224, 196),
        "portal": (110, 196, 255),
        "plaque": (222, 184, 96),
    }[pat])
    c_accent = _parse_hex(colors.get("accent"), {
        "starfield": (255, 242, 196),
        "marble": (214, 174, 84),
        "stone": (96, 108, 138),
        "brass": (118, 82, 28),
        "wood": (128, 92, 58),
        "stained_glass": (248, 210, 112),
        "aurora": (176, 104, 246),
        "portal": (236, 152, 255),
        "plaque": (128, 216, 255),
    }[pat])

    rng = random.Random(seed)
    stars = [(rng.random(), rng.random(), 0.5 + rng.random() * 0.5, rng.random()) for _ in range(max(40, (w * h) // 240))]

    out = bytearray(w * h * frames * 4)

    for fi in range(frames):
        phase = (2.0 * math.pi * fi) / frames
        y_base = fi * h
        for y in range(h):
            v = y / float(h)
            for x in range(w):
                u = x / float(w)
                r, g, b = c_primary

                if pat == "starfield":
                    neb = _fbm(u, v, 4, seed, 3)
                    band = math.exp(-((v - 0.5 + 0.14 * math.sin(u * 2.0 * math.pi)) ** 2) * 18.0)
                    r, g, b = _lerp_rgb(c_primary, c_secondary, 0.72 * band * neb + 0.18 * neb)
                    # Subtle grid meridian lines for an observatory sky-dome feel
                    gx = min(abs((u * 4.0) % 1.0), 1.0 - abs((u * 4.0) % 1.0))
                    gy = min(abs((v * 4.0) % 1.0), 1.0 - abs((v * 4.0) % 1.0))
                    if gx < 0.012 or gy < 0.012:
                        r, g, b = _lerp_rgb((r, g, b), c_accent, 0.14)

                elif pat == "marble":
                    # Checkerboard twilight marble with gold grout & organic veins
                    tx = (u * 2.0) % 1.0
                    ty = (v * 2.0) % 1.0
                    checker = (int(u * 2.0) + int(v * 2.0)) % 2
                    base = c_primary if checker == 0 else _lerp_rgb(c_primary, c_secondary, 0.45)
                    n = _fbm(u, v, 4, seed, 3)
                    vein = abs(math.sin((u * 3.0 + v * 2.0 + n * 1.8) * math.pi))
                    vein_k = max(0.0, 1.0 - vein * 7.0)
                    r, g, b = _lerp_rgb(base, c_secondary, 0.55 * vein_k + 0.18 * n)
                    border = min(tx, 1.0 - tx, ty, 1.0 - ty)
                    if border < 0.032:
                        r, g, b = _lerp_rgb(c_accent, (255, 232, 168), 0.35 if border < 0.015 else 0.0)
                    else:
                        # Subtle corner compass diamond
                        dx = abs(tx - 0.5)
                        dy = abs(ty - 0.5)
                        if abs(dx + dy - 0.24) < 0.018:
                            r, g, b = _lerp_rgb((r, g, b), c_accent, 0.55)

                elif pat == "stone":
                    rows = 4
                    row_i = int(v * rows)
                    rv = (v * rows) % 1.0
                    ru = (u * 2.0 + (0.5 if row_i % 2 else 0.0)) % 1.0
                    n = _fbm(u, v, 6, seed, 3)
                    r, g, b = _lerp_rgb(c_secondary, c_primary, 0.4 + 0.55 * n)
                    if rv < 0.07 or ru < 0.04:
                        r, g, b = _lerp_rgb(c_secondary, (12, 14, 24), 0.6)
                    elif rv < 0.13 or ru < 0.08:
                        r, g, b = _lerp_rgb((r, g, b), c_accent, 0.32)
                    elif rv > 0.92:
                        r, g, b = _lerp_rgb((r, g, b), (14, 16, 28), 0.35)

                elif pat == "brass":
                    grain = _fbm(u, v * 0.25, 8, seed, 2)
                    sheen = 0.5 + 0.5 * math.sin((u + v * 0.5) * 2.0 * math.pi)
                    r, g, b = _lerp_rgb(c_primary, c_secondary, 0.55 * sheen + 0.35 * grain)
                    edge = min(v, 1.0 - v)
                    if edge < 0.08:
                        r, g, b = _lerp_rgb(c_accent, c_secondary, 0.25)
                    elif 0.11 < edge < 0.15:
                        r, g, b = _lerp_rgb(c_secondary, (255, 244, 200), 0.55)

                elif pat == "wood":
                    planks = 4
                    pv = (v * planks) % 1.0
                    grain = _fbm(u * 0.5, v * 4.0, 4, seed, 3)
                    ring = 0.5 + 0.5 * math.sin((v * 14.0 + grain * 3.5) * math.pi)
                    r, g, b = _lerp_rgb(c_secondary, c_primary, 0.35 + 0.65 * ring)
                    if pv < 0.05:
                        r, g, b = _lerp_rgb(c_secondary, (18, 12, 8), 0.7)
                    elif pv < 0.09:
                        r, g, b = _lerp_rgb((r, g, b), c_accent, 0.28)

                elif pat == "stained_glass":
                    # Gothic arched window frame + luminous moon/star rosette
                    cx = (u - 0.5) * 2.0
                    cy = (v - 0.5) * 2.0
                    arch_top = math.hypot(cx, max(0.0, -cy - 0.15) * 1.15)
                    in_frame = abs(cx) > 0.86 or v > 0.92 or (cy < -0.15 and arch_top > 0.86)
                    if in_frame:
                        r, g, b = (26, 28, 42)
                    else:
                        grad = 1.0 - 0.65 * v
                        r, g, b = _lerp_rgb(c_primary, c_secondary, grad * 0.85)
                        # Rosette circle in upper arch
                        d_rose = math.hypot(cx, cy + 0.22)
                        ang = math.atan2(cy + 0.22, cx)
                        if d_rose < 0.42:
                            petal = 0.5 + 0.5 * math.cos(ang * 8.0)
                            r, g, b = _lerp_rgb(c_secondary, c_accent, 0.4 + 0.5 * petal * (1.0 - d_rose / 0.42))
                            if abs(d_rose - 0.40) < 0.035 or abs(d_rose - 0.18) < 0.025:
                                r, g, b = (28, 30, 46)
                        # Lead mullions
                        if abs(cx) < 0.035 or abs(abs(cx) - 0.44) < 0.028 or abs(cy - 0.36) < 0.03:
                            r, g, b = (24, 26, 40)

                elif pat == "aurora":
                    wave1 = 0.50 + 0.20 * math.sin(u * 2.0 * math.pi + phase) + 0.08 * math.cos(u * 4.0 * math.pi - phase)
                    wave2 = 0.46 + 0.16 * math.cos(u * 2.0 * math.pi - phase * 1.0)
                    d1 = math.exp(-((v - wave1) ** 2) * 32.0)
                    d2 = math.exp(-((v - wave2) ** 2) * 22.0)
                    shimmer = 0.65 + 0.35 * math.sin(u * 12.0 * math.pi + phase * 2.0)
                    r, g, b = c_primary
                    r, g, b = _lerp_rgb((r, g, b), c_secondary, min(1.0, d1 * shimmer * 1.05))
                    r, g, b = _lerp_rgb((r, g, b), c_accent, min(1.0, d2 * 0.85))
                    if v < 0.06 or v > 0.94:
                        r, g, b = _lerp_rgb((r, g, b), (218, 178, 92), 0.75)

                elif pat == "portal":
                    dx = (u - 0.5) * 2.0
                    dy = (v - 0.5) * 2.0
                    rad = math.hypot(dx, dy)
                    ang = math.atan2(dy, dx)
                    swirl = 0.5 + 0.5 * math.sin(rad * 12.0 - ang * 3.0 - phase)
                    core = math.exp(-rad * rad * 3.5)
                    r, g, b = _lerp_rgb(c_primary, c_secondary, swirl * max(0.0, 1.0 - rad * 0.65))
                    r, g, b = _lerp_rgb((r, g, b), c_accent, min(1.0, core * 0.9 + (0.45 if abs(rad - 0.82) < 0.07 else 0.0)))
                    if rad > 0.92:
                        r, g, b = _lerp_rgb((46, 36, 72), (222, 184, 96), 0.65 if rad < 0.96 else 0.2)

                elif pat == "plaque":
                    dx = abs(u - 0.5) * 2.0
                    dy = abs(v - 0.5) * 2.0
                    if dx > 0.88 or dy > 0.88:
                        r, g, b = c_secondary
                    elif dx > 0.82 or dy > 0.82:
                        r, g, b = _lerp_rgb(c_primary, c_secondary, 0.3)
                    else:
                        rad = math.hypot(dx, dy)
                        ang = math.atan2(v - 0.5, u - 0.5)
                        star = 0.5 + 0.5 * math.cos(ang * 8.0)
                        glow = math.exp(-rad * 2.8)
                        r, g, b = _lerp_rgb(c_primary, c_accent, glow * 0.7)
                        if rad < 0.28 + 0.24 * star and rad > 0.16:
                            r, g, b = _lerp_rgb((r, g, b), c_secondary, 0.9)
                        elif rad <= 0.16:
                            r, g, b = _lerp_rgb(c_accent, (255, 250, 232), 0.7)

                idx = ((y_base + y) * w + x) * 4
                out[idx] = r
                out[idx + 1] = g
                out[idx + 2] = b
                out[idx + 3] = 255

        # Overlay twinkling stars on starfield / aurora frames
        if pat in ("starfield", "aurora"):
            for su, sv, bright, s_off in stars:
                sx = int(su * w) % w
                sy = int(sv * h) % h
                tw = 0.65 + 0.35 * math.sin(phase + s_off * 2.0 * math.pi) if frames > 1 else 1.0
                k = bright * tw * (0.95 if pat == "starfield" else 0.55)
                idx = ((y_base + sy) * w + sx) * 4
                cur = (out[idx], out[idx + 1], out[idx + 2])
                nr, ng, nb = _lerp_rgb(cur, c_accent, k)
                out[idx], out[idx + 1], out[idx + 2] = nr, ng, nb
                if bright > 0.85 and pat == "starfield":
                    for ox, oy in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                        nx, ny = (sx + ox) % w, (sy + oy) % h
                        nidx = ((y_base + ny) * w + nx) * 4
                        nc = (out[nidx], out[nidx + 1], out[nidx + 2])
                        cr, cg, cb = _lerp_rgb(nc, c_accent, k * 0.45)
                        out[nidx], out[nidx + 1], out[nidx + 2] = cr, cg, cb

    return image.Image(w, h * frames, bytes(out))


# ---------------------------------------------------------------------------
# Procedural WAV soundscapes (pure Python stdlib PCM 16-bit mono)
# ---------------------------------------------------------------------------

SOUND_PRESETS = ("ambient_twilight", "chime_enter", "soft_thud", "chime_exit")


def generate_wav(preset: str, duration_s: float = 3.0, sample_rate: int = 22050) -> bytes:
    """Synthesize a clean 16-bit mono PCM WAV for V-Chat's sound.htm soundscapes."""
    kind = str(preset).strip().lower()
    if kind not in SOUND_PRESETS:
        raise ValueError(f"unknown sound preset {preset!r}; choose from {', '.join(SOUND_PRESETS)}")
    duration_s = max(0.15, min(12.0, float(duration_s)))
    n_samples = int(sample_rate * duration_s)
    samples = bytearray(n_samples * 2)

    for i in range(n_samples):
        t = i / float(sample_rate)
        frac = i / float(max(1, n_samples - 1))
        val = 0.0
        if kind == "ambient_twilight":
            # Seamless looping Dmaj9 twilight pad (fundamental frequencies tuned to exact cycles)
            freqs = (146.83, 220.0, 293.66, 369.99, 440.0)
            env = 0.78 + 0.22 * math.sin(2.0 * math.pi * frac)
            for k, f in enumerate(freqs):
                # Snap frequency to integer cycles over duration_s so the loop never clicks
                cycles = max(1, round(f * duration_s))
                val += math.sin(2.0 * math.pi * cycles * frac + k * 0.7) / (len(freqs) + k * 0.4)
            val *= 0.28 * env
        elif kind == "chime_enter":
            # Ascending crystalline arpeggio (D5 -> F#5 -> A5 -> D6)
            notes = ((0.0, 587.33), (0.14, 739.99), (0.28, 880.0), (0.42, 1174.66))
            for start, f in notes:
                if t >= start:
                    dt = t - start
                    env = math.exp(-dt * 4.2) * min(1.0, dt * 80.0)
                    val += env * (0.7 * math.sin(2.0 * math.pi * f * dt) + 0.3 * math.sin(4.0 * math.pi * f * dt))
            val *= 0.24
        elif kind == "chime_exit":
            notes = ((0.0, 880.0), (0.16, 659.25), (0.32, 587.33))
            for start, f in notes:
                if t >= start:
                    dt = t - start
                    env = math.exp(-dt * 4.5) * min(1.0, dt * 80.0)
                    val += env * math.sin(2.0 * math.pi * f * dt)
            val *= 0.24
        elif kind == "soft_thud":
            env = math.exp(-t * 18.0) * min(1.0, t * 200.0)
            freq = 120.0 * math.exp(-t * 6.0) + 55.0
            val = 0.38 * env * math.sin(2.0 * math.pi * freq * t)

        s16 = max(-32767, min(32767, int(val * 32767.0)))
        struct.pack_into("<h", samples, i * 2, s16)

    buf = io.BytesIO()
    with wave.open(buf, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(sample_rate)
        wf.writeframes(bytes(samples))
    return buf.getvalue()


# ---------------------------------------------------------------------------
# Procedural 20-frame V-Chat 2.0 Avatar Renderer (hard-edge alpha, zero green halo)
# ---------------------------------------------------------------------------

class _Canvas:
    """Crisp 128x128 RGBA drawing surface with binary alpha edges (clean V-Chat green-key)."""

    def __init__(self, width: int = 128, height: int = 128):
        self.w = width
        self.h = height
        self.buf = bytearray(width * height * 4)  # transparent alpha=0

    def plot(self, x: int, y: int, rgb):
        if 0 <= x < self.w and 0 <= y < self.h:
            i = (y * self.w + x) * 4
            self.buf[i] = rgb[0]
            self.buf[i + 1] = rgb[1]
            self.buf[i + 2] = rgb[2]
            self.buf[i + 3] = 255

    def ellipse(self, cx: float, cy: float, rx: float, ry: float, rgb, outline=None):
        x0 = max(0, int(math.floor(cx - rx - 1)))
        x1 = min(self.w - 1, int(math.ceil(cx + rx + 1)))
        y0 = max(0, int(math.floor(cy - ry - 1)))
        y1 = min(self.h - 1, int(math.ceil(cy + ry + 1)))
        inv_rx = 1.0 / max(0.5, rx)
        inv_ry = 1.0 / max(0.5, ry)
        for y in range(y0, y1 + 1):
            dy = (y - cy) * inv_ry
            for x in range(x0, x1 + 1):
                dx = (x - cx) * inv_rx
                d2 = dx * dx + dy * dy
                if d2 <= 1.0:
                    if outline is not None and d2 >= 0.78:
                        self.plot(x, y, outline)
                    else:
                        self.plot(x, y, rgb)

    def rect(self, x0: float, y0: float, x1: float, y1: float, rgb):
        ix0, ix1 = max(0, int(round(min(x0, x1)))), min(self.w - 1, int(round(max(x0, x1))))
        iy0, iy1 = max(0, int(round(min(y0, y1)))), min(self.h - 1, int(round(max(y0, y1))))
        for y in range(iy0, iy1 + 1):
            for x in range(ix0, ix1 + 1):
                self.plot(x, y, rgb)

    def poly(self, pts, rgb):
        ys = [p[1] for p in pts]
        y0 = max(0, int(math.floor(min(ys))))
        y1 = min(self.h - 1, int(math.ceil(max(ys))))
        n = len(pts)
        for y in range(y0, y1 + 1):
            py = y + 0.5
            xs = []
            for i in range(n):
                x1, y1p = pts[i]
                x2, y2p = pts[(i + 1) % n]
                if (y1p <= py < y2p) or (y2p <= py < y1p):
                    xs.append(x1 + (py - y1p) * (x2 - x1) / (y2p - y1p))
            xs.sort()
            for j in range(0, len(xs) - 1, 2):
                a = max(0, int(math.ceil(xs[j])))
                b = min(self.w - 1, int(math.floor(xs[j + 1])))
                for x in range(a, b + 1):
                    self.plot(x, y, rgb)

    def line(self, x0: float, y0: float, x1: float, y1: float, rgb, thickness: float = 1.6):
        steps = max(2, int(math.hypot(x1 - x0, y1 - y0) * 2.0))
        r = max(0.6, thickness * 0.5)
        for s in range(steps + 1):
            t = s / float(steps)
            cx = x0 + (x1 - x0) * t
            cy = y0 + (y1 - y0) * t
            if r <= 0.9:
                self.plot(int(round(cx)), int(round(cy)), rgb)
            else:
                self.ellipse(cx, cy, r, r, rgb)

    def star(self, cx: float, cy: float, radius: float, rgb):
        self.line(cx - radius, cy, cx + radius, cy, rgb, 1.4)
        self.line(cx, cy - radius, cx, cy + radius, rgb, 1.4)
        d = radius * 0.55
        self.line(cx - d, cy - d, cx + d, cy + d, rgb, 1.1)
        self.line(cx - d, cy + d, cx + d, cy - d, rgb, 1.1)

    def to_image(self) -> image.Image:
        return image.Image(self.w, self.h, bytes(self.buf))


def render_character_frames(colors: dict | None = None, accessory: str = "lantern") -> list[image.Image]:
    """Render 20 crisp 128x128 RGBA frames matching V-Chat 2.0's exact avatar frame slots.

    Frame order:
      0 Front, 1 Back, 2 Idle A, 3 Idle B, 4 Happy, 5 Wave A, 6 Wave B,
      7 Sad, 8 Angry, 9 Shrug, 10 Flirt A, 11 Flirt B,
      12-13 Silly 1 A/B, 14-15 Silly 2 A/B, 16-17 Silly 3 A/B, 18-19 Silly 4 A/B.
    """
    colors = colors or {}
    cloak = _parse_hex(colors.get("cloak"), (46, 38, 102))
    cloak_dark = _lerp_rgb(cloak, (16, 14, 42), 0.55)
    cloak_hi = _lerp_rgb(cloak, (112, 98, 186), 0.42)
    tunic = _parse_hex(colors.get("tunic"), (76, 62, 142))
    trim = _parse_hex(colors.get("trim"), (228, 188, 92))
    trim_hi = _lerp_rgb(trim, (255, 244, 198), 0.45)
    hair = _parse_hex(colors.get("hair"), (28, 24, 52))
    hair_hi = _lerp_rgb(hair, (110, 96, 172), 0.38)
    skin = _parse_hex(colors.get("skin"), (236, 206, 186))
    skin_sh = _lerp_rgb(skin, (176, 134, 116), 0.35)
    glow = _parse_hex(colors.get("glow"), (126, 226, 255))
    eye_col = _parse_hex(colors.get("eyes"), (74, 194, 244))
    outline = (20, 18, 36)

    def draw_pose(pose_idx: int) -> image.Image:
        c = _Canvas(128, 128)

        # Pose animation offsets
        bob = 0.0
        tilt = 0.0
        is_back = (pose_idx == 1)
        if pose_idx == 2:
            bob = -1.0
        elif pose_idx == 3:
            bob = 1.0
        elif pose_idx == 4:
            bob = -2.5
        elif pose_idx in (5, 6):
            bob = -1.5 if pose_idx == 5 else -0.5
        elif pose_idx == 7:
            bob = 3.0
        elif pose_idx == 8:
            bob = -1.0
        elif pose_idx == 9:
            bob = 1.0
        elif pose_idx in (10, 11):
            tilt = -2.5 if pose_idx == 10 else 2.5
        elif pose_idx >= 12:
            # Silly 1..4: floating starlight spin & juggling
            silly_step = pose_idx - 12
            bob = -4.0 - 2.5 * math.sin(silly_step * math.pi * 0.5)
            tilt = 4.0 * math.sin(silly_step * math.pi * 0.5)

        cx = 64.0 + tilt * 0.6
        head_y = 33.0 + bob
        sh_y = 54.0 + bob
        hem_y = 114.0 + min(2.0, bob * 0.5)

        # Ground contact shadow
        c.ellipse(64, 119, 24, 5, (24, 22, 44))

        # Back hair / hood mantle
        c.ellipse(cx, head_y + 4, 22, 22, cloak_dark, outline=outline)
        c.ellipse(cx, head_y + 2, 19, 19, cloak)

        # Cloak body silhouette (layered twilight mantle)
        flare = 28.0 if pose_idx < 12 else 32.0
        c.poly([
            (cx - 18, sh_y - 2), (cx + 18, sh_y - 2),
            (cx + flare + 2, hem_y + 1), (cx - flare - 2, hem_y + 1),
        ], outline)
        c.poly([
            (cx - 16, sh_y), (cx + 16, sh_y),
            (cx + flare, hem_y), (cx - flare, hem_y),
        ], cloak_dark)
        c.poly([
            (cx - 14, sh_y), (cx + 14, sh_y),
            (cx + flare - 5, hem_y - 1), (cx - flare + 5, hem_y - 1),
        ], cloak)

        # Gold hem trim & center stole
        c.poly([
            (cx - flare + 2, hem_y - 5), (cx + flare - 2, hem_y - 5),
            (cx + flare, hem_y), (cx - flare, hem_y),
        ], trim)

        if not is_back:
            # Inner tunic & sash
            c.poly([
                (cx - 10, sh_y + 2), (cx + 10, sh_y + 2),
                (cx + 13, hem_y - 5), (cx - 13, hem_y - 5),
            ], tunic)
            # Cloak lapel highlights
            c.line(cx - 12, sh_y + 2, cx - 18, hem_y - 6, cloak_hi, 3.0)
            c.line(cx + 12, sh_y + 2, cx + 18, hem_y - 6, cloak_hi, 3.0)
            # Gold collar clasp & star emblem
            c.line(cx - 13, sh_y + 1, cx + 13, sh_y + 1, trim, 3.5)
            c.ellipse(cx, sh_y + 4, 4.5, 4.5, trim_hi, outline=outline)
            c.star(cx, sh_y + 24, 6.0, trim_hi)
            # Boots peeking under hem
            c.ellipse(cx - 9, hem_y + 2, 6, 3.5, outline)
            c.ellipse(cx + 9, hem_y + 2, 6, 3.5, outline)
        else:
            # Back view: crescent & constellation embroidered on twilight cloak
            c.ellipse(cx, sh_y + 26, 11, 11, trim)
            c.ellipse(cx + 4, sh_y + 24, 9, 9, cloak)
            for sx, sy in ((cx - 12, sh_y + 14), (cx + 13, sh_y + 16), (cx - 8, sh_y + 42), (cx + 10, sh_y + 40)):
                c.star(sx, sy, 3.0, trim_hi)
            # Back of hair & hood crest
            c.ellipse(cx, head_y + 6, 16, 18, hair, outline=outline)
            c.line(cx - 7, head_y + 3, cx - 5, head_y + 18, hair_hi, 2.0)
            c.line(cx + 7, head_y + 3, cx + 5, head_y + 18, hair_hi, 2.0)

        # Arms & accessory (drawn per pose!)
        left_sh = (cx - 16, sh_y + 6)
        right_sh = (cx + 16, sh_y + 6)
        # Default relaxed arms
        left_hand = (cx - 26, sh_y + 30)
        right_hand = (cx + 26, sh_y + 30)
        if pose_idx == 2:
            right_hand = (cx + 27, sh_y + 28)
        elif pose_idx == 3:
            right_hand = (cx + 25, sh_y + 31)
        elif pose_idx == 4:  # Happy: both arms raised cheerfully
            left_hand = (cx - 34, sh_y - 12)
            right_hand = (cx + 34, sh_y - 12)
        elif pose_idx == 5:  # Wave A: right hand high waving out
            right_hand = (cx + 38, sh_y - 20)
            left_hand = (cx - 24, sh_y + 28)
        elif pose_idx == 6:  # Wave B: right hand waving inward
            right_hand = (cx + 26, sh_y - 24)
            left_hand = (cx - 24, sh_y + 28)
        elif pose_idx == 7:  # Sad: slumped arms inward
            left_hand = (cx - 18, sh_y + 36)
            right_hand = (cx + 18, sh_y + 36)
        elif pose_idx == 8:  # Angry: hands on hips / tense
            left_hand = (cx - 32, sh_y + 18)
            right_hand = (cx + 32, sh_y + 18)
        elif pose_idx == 9:  # Shrug: palms out & up
            left_hand = (cx - 36, sh_y + 4)
            right_hand = (cx + 36, sh_y + 4)
        elif pose_idx in (10, 11):  # Flirt A/B: hand near chin + sparkle
            left_hand = (cx - 24, sh_y + 26)
            right_hand = (cx + 18, head_y + 12 if pose_idx == 10 else head_y + 15)
        elif pose_idx >= 12:  # Silly 1..4: juggling starlight orbs
            ang = (pose_idx - 12) * math.pi * 0.5
            left_hand = (cx - 34, sh_y + 2 + 10 * math.sin(ang))
            right_hand = (cx + 34, sh_y + 2 - 10 * math.sin(ang))

        if not is_back:
            # Sleeves & hands
            c.line(left_sh[0], left_sh[1], left_hand[0], left_hand[1], outline, 11.0)
            c.line(left_sh[0], left_sh[1], left_hand[0], left_hand[1], cloak, 8.0)
            c.line(right_sh[0], right_sh[1], right_hand[0], right_hand[1], outline, 11.0)
            c.line(right_sh[0], right_sh[1], right_hand[0], right_hand[1], cloak, 8.0)
            c.ellipse(left_hand[0], left_hand[1], 4.5, 4.5, skin, outline=outline)
            c.ellipse(right_hand[0], right_hand[1], 4.5, 4.5, skin, outline=outline)

            # Accessory: brass astrolabe lantern or glowing starlight orb
            if accessory == "lantern" and pose_idx not in (4, 8, 9):
                lx, ly = left_hand[0] - 2, left_hand[1] + 10
                c.line(left_hand[0], left_hand[1], lx, ly - 5, trim, 1.8)
                lantern_glow = (255, 130, 96) if pose_idx == 8 else ((92, 116, 152) if pose_idx == 7 else glow)
                c.ellipse(lx, ly + 2, 7.5, 8.5, trim, outline=outline)
                c.ellipse(lx, ly + 2, 5.0, 5.8, lantern_glow)
                c.ellipse(lx - 1, ly + 1, 2.2, 2.5, (255, 255, 245))
            elif accessory == "orb":
                ox, oy = left_hand[0], left_hand[1] - 6
                c.ellipse(ox, oy, 7.0, 7.0, glow, outline=trim)
                c.ellipse(ox - 2, oy - 2, 2.5, 2.5, (255, 255, 255))

            # Neck & face
            c.rect(cx - 4, head_y + 12, cx + 4, sh_y + 2, skin_sh)
            c.ellipse(cx, head_y + 2, 14.5, 15.5, skin, outline=outline)
            # Soft hair frame & bangs (clear of eyebrows and eyes across all expressions)
            c.ellipse(cx, head_y - 9.5, 15.8, 7.5, hair, outline=outline)
            c.poly([(cx - 15.5, head_y - 7), (cx - 11.5, head_y + 13), (cx - 17, head_y + 9)], hair)
            c.poly([(cx + 15.5, head_y - 7), (cx + 11.5, head_y + 13), (cx + 17, head_y + 9)], hair)
            c.line(cx - 9, head_y - 12, cx + 6, head_y - 13, hair_hi, 2.2)
            # Circlet / starlight brow pin
            c.line(cx - 12, head_y - 8, cx + 12, head_y - 8, trim, 1.8)
            c.star(cx, head_y - 10, 3.2, trim_hi)

            # Eyes & mouth expressions per V-Chat gesture!
            ey = head_y + 2
            my = head_y + 10
            if pose_idx == 3:  # Idle B: gentle blink
                c.line(cx - 7, ey, cx - 3, ey, outline, 1.8)
                c.line(cx + 3, ey, cx + 7, ey, outline, 1.8)
                c.line(cx - 3, my, cx + 3, my, outline, 1.5)
            elif pose_idx == 4:  # Happy: smiling eyes + bright grin
                c.line(cx - 8, ey + 1, cx - 5, ey - 2, outline, 1.8)
                c.line(cx - 5, ey - 2, cx - 2, ey + 1, outline, 1.8)
                c.line(cx + 2, ey + 1, cx + 5, ey - 2, outline, 1.8)
                c.line(cx + 5, ey - 2, cx + 8, ey + 1, outline, 1.8)
                c.line(cx - 5, my - 1, cx, my + 2, outline, 1.8)
                c.line(cx, my + 2, cx + 5, my - 1, outline, 1.8)
            elif pose_idx == 7:  # Sad: downcast brows & frown
                c.ellipse(cx - 5, ey + 1, 2.4, 2.4, eye_col, outline=outline)
                c.ellipse(cx + 5, ey + 1, 2.4, 2.4, eye_col, outline=outline)
                c.line(cx - 8, ey - 2, cx - 3, ey - 4, outline, 1.6)
                c.line(cx + 3, ey - 4, cx + 8, ey - 2, outline, 1.6)
                c.line(cx - 4, my + 2, cx, my, outline, 1.6)
                c.line(cx, my, cx + 4, my + 2, outline, 1.6)
            elif pose_idx == 8:  # Angry: angled brows + intense eyes
                c.ellipse(cx - 5, ey, 2.6, 2.4, (255, 118, 84), outline=outline)
                c.ellipse(cx + 5, ey, 2.6, 2.4, (255, 118, 84), outline=outline)
                c.line(cx - 8, ey - 4, cx - 2, ey - 1, outline, 2.0)
                c.line(cx + 2, ey - 1, cx + 8, ey - 4, outline, 2.0)
                c.line(cx - 4, my + 1, cx + 4, my + 1, outline, 1.8)
            elif pose_idx in (10, 11):  # Flirt A/B: wink + warm smile
                c.ellipse(cx - 5, ey, 2.8, 3.0, eye_col, outline=outline)
                c.plot(int(cx - 6), int(ey - 1), (255, 255, 255))
                c.line(cx + 3, ey, cx + 8, ey + (1 if pose_idx == 10 else -1), outline, 1.8)
                c.line(cx - 4, my, cx, my + 2, outline, 1.6)
                c.line(cx, my + 2, cx + 4, my - 1, outline, 1.6)
            else:  # Front, Idle A, Wave, Shrug, Silly: expressive bright eyes
                c.ellipse(cx - 5, ey, 2.8, 3.0, eye_col, outline=outline)
                c.ellipse(cx + 5, ey, 2.8, 3.0, eye_col, outline=outline)
                c.plot(int(cx - 6), int(ey - 1), (255, 255, 255))
                c.plot(int(cx + 4), int(ey - 1), (255, 255, 255))
                if pose_idx in (5, 6):
                    c.line(cx - 4, my - 1, cx, my + 1.5, outline, 1.6)
                    c.line(cx, my + 1.5, cx + 4, my - 1, outline, 1.6)
                elif pose_idx == 9:
                    c.ellipse(cx, my + 1, 2.5, 2.0, outline)
                elif pose_idx >= 12:
                    c.ellipse(cx, my + 1, 3.5, 3.2, (214, 96, 118), outline=outline)
                else:
                    c.line(cx - 3.5, my, cx, my + 1, outline, 1.5)
                    c.line(cx, my + 1, cx + 3.5, my, outline, 1.5)

        # Expressive particle accents for gestures (keeps each pose unmistakable even at distance!)
        if pose_idx == 4:  # Happy sparkles
            c.star(cx - 34, head_y - 10, 5.5, trim_hi)
            c.star(cx + 34, head_y - 10, 5.5, glow)
        elif pose_idx in (5, 6):  # Wave motion arcs
            wx = right_hand[0] + (7 if pose_idx == 5 else -7)
            wy = right_hand[1] - 6
            c.star(wx, wy, 4.5, glow)
        elif pose_idx == 8:  # Angry spark
            c.star(cx + 22, head_y - 12, 5.5, (255, 108, 72))
        elif pose_idx in (10, 11):  # Flirt twin starlight glints
            c.star(cx + 26, head_y - 6 if pose_idx == 10 else head_y - 10, 5.0, (255, 178, 224))
            c.star(cx - 24, head_y - 12, 3.5, trim_hi)
        elif pose_idx >= 12:  # Silly orbiting celestial orbs
            step = pose_idx - 12
            for k in range(3):
                a = (step * 0.785) + k * (2.0 * math.pi / 3.0)
                ox = cx + 34.0 * math.cos(a)
                oy = head_y - 2.0 + 18.0 * math.sin(a)
                col = (glow, trim_hi, (214, 148, 255))[k]
                c.ellipse(ox, oy, 4.8, 4.8, col, outline=outline)
                c.star(ox, oy, 3.0, (255, 255, 255))

        return c.to_image()

    return [draw_pose(i) for i in range(20)]
