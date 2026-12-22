/* V-Chat avatar formats for the browser and Node: 8-bit PNG, private avatars (.vwp),
   RIFF palettes, colour reduction and a small ZIP writer.
   Part of OpenVChat (Apache-2.0 with the AI Attribution Addendum). The formats are
   described in docs/formats.md; python/vchatfmt is the reference implementation. */
(function (root, factory) {
  const api = factory();
  if (typeof module === "object" && module.exports) module.exports = api;
  else root.VChat = api;
})(typeof globalThis !== "undefined" ? globalThis : this, function () {
  "use strict";

  const FRAME = 128, COUNT = 20, WIDTH = 128, HEIGHT = FRAME * COUNT;
  const GREEN = [0, 255, 0];
  const GREEN_INDEX = 250;          // where an adaptive palette keeps the transparent green
  const FRAMES = ["Front", "Back", "Idle A", "Idle B", "Happy", "Wave A", "Wave B", "Sad", "Angry", "Shrug",
    "Flirt A", "Flirt B", "Silly 1 A", "Silly 1 B", "Silly 2 A", "Silly 2 B", "Silly 3 A", "Silly 3 B",
    "Silly 4 A", "Silly 4 B"];
  // Where Avatar Wizard's editor shows each frame of the file (its table at 0x00413068).
  const EDITOR_SLOT = [0, 1, 2, 3, 4, 8, 9, 5, 6, 7, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19];

  function alternate(a, b, every, until) {
    const steps = [[1, a]];
    for (let t = every, cur = b; t < until; t += every, cur = cur === a ? b : a) steps.push([t, cur]);
    steps.push([until, 0]);
    return steps;
  }
  // The twelve gestures as V-Chat 2.0 and Avatar Wizard time them: [ms, frame shown from then on].
  const GESTURES = [
    { name: "Idle A", steps: [[1, 2], [1000, 0]] },
    { name: "Idle B", steps: [[1, 3], [500, 0]] },
    { name: "Happy", steps: [[1, 4], [4000, 0]] },
    { name: "Wave", steps: alternate(5, 6, 500, 2000) },
    { name: "Sad", steps: [[1, 7], [5000, 0]] },
    { name: "Angry", steps: [[1, 8], [5000, 0]] },
    { name: "Shrug", steps: [[1, 9], [2000, 0]] },
    { name: "Flirt", steps: [[1, 10], [500, 11], [3500, 0]] },
    { name: "Silly 1", steps: [[1, 12], [500, 13], [3500, 0]] },
    { name: "Silly 2", steps: alternate(14, 15, 125, 2000) },
    { name: "Silly 3", steps: alternate(16, 17, 250, 2000) },
    { name: "Silly 4", steps: alternate(18, 19, 500, 3000) },
  ];

  function frameAt(gesture, ms) {
    let f = 0;
    for (const [t, frame] of gesture.steps) if (ms >= t) f = frame;
    return f;
  }

  // ---- CRC-32 and zlib -------------------------------------------------------

  const CRC = new Uint32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    CRC[n] = c >>> 0;
  }
  function crc32(bytes) {
    let c = 0xFFFFFFFF;
    for (let i = 0; i < bytes.length; i++) c = CRC[(c ^ bytes[i]) & 0xFF] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
  }

  async function through(bytes, stream) {
    const out = new Blob([bytes]).stream().pipeThrough(stream);
    return new Uint8Array(await new Response(out).arrayBuffer());
  }
  const deflate = (b) => through(b, new CompressionStream("deflate"));
  const inflate = (b) => through(b, new DecompressionStream("deflate"));

  function concat(parts) {
    const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
    let at = 0;
    for (const p of parts) { out.set(p, at); at += p.length; }
    return out;
  }

  // ---- PNG -----------------------------------------------------------------------

  const PNG_SIGNATURE = new Uint8Array([137, 80, 78, 71, 13, 10, 26, 10]);

  function isPng(bytes) {
    return bytes.length > 8 && PNG_SIGNATURE.every((b, i) => bytes[i] === b);
  }

  function chunk(type, data) {
    const out = new Uint8Array(12 + data.length);
    const dv = new DataView(out.buffer);
    dv.setUint32(0, data.length);
    for (let i = 0; i < 4; i++) out[4 + i] = type.charCodeAt(i);
    out.set(data, 8);
    dv.setUint32(8 + data.length, crc32(out.subarray(4, 8 + data.length)));
    return out;
  }

  /** Encodes an 8-bit palette PNG: indices are one byte per pixel, palette is [[r,g,b], ...]. */
  async function encodePng8(width, height, indices, palette, dpi = 72) {
    const ihdr = new Uint8Array(13);
    const h = new DataView(ihdr.buffer);
    h.setUint32(0, width);
    h.setUint32(4, height);
    ihdr[8] = 8; ihdr[9] = 3;
    const plte = new Uint8Array(palette.length * 3);
    palette.forEach((c, i) => plte.set(c, i * 3));
    const phys = new Uint8Array(9);
    const ppm = Math.round(dpi / 0.0254);
    new DataView(phys.buffer).setUint32(0, ppm);
    new DataView(phys.buffer).setUint32(4, ppm);
    phys[8] = 1;
    const raw = new Uint8Array(height * (width + 1));
    for (let y = 0; y < height; y++) raw.set(indices.subarray(y * width, (y + 1) * width), y * (width + 1) + 1);
    return concat([PNG_SIGNATURE, chunk("IHDR", ihdr), chunk("PLTE", plte), chunk("pHYs", phys),
      chunk("IDAT", await deflate(raw)), chunk("IEND", new Uint8Array(0))]);
  }

  function paeth(a, b, c) {
    const p = a + b - c, pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
  }

  /** Reads a PNG's header and, for 8-bit palette images, its pixels and palette exactly.
      Other PNGs come back with indexed: false; decode those with the browser. */
  async function decodePng(bytes) {
    if (!isPng(bytes)) throw new Error("not a PNG file");
    const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    let pos = 8, head = null, palette = [], alpha = null;
    const idat = [];
    while (pos + 8 <= bytes.length) {
      const len = dv.getUint32(pos);
      const type = String.fromCharCode(...bytes.subarray(pos + 4, pos + 8));
      const body = bytes.subarray(pos + 8, pos + 8 + len);
      if (type === "IHDR") head = { width: dv.getUint32(pos + 8), height: dv.getUint32(pos + 12),
        depth: body[8], colourType: body[9], interlace: body[12] };
      else if (type === "PLTE") for (let i = 0; i + 2 < body.length; i += 3) palette.push([body[i], body[i + 1], body[i + 2]]);
      else if (type === "tRNS") alpha = body.slice();
      else if (type === "IDAT") idat.push(body);
      else if (type === "IEND") break;
      pos += 12 + len;
    }
    if (!head) throw new Error("the PNG has no header");
    const out = { width: head.width, height: head.height, indexed: false, palette, alpha };
    if (head.colourType !== 3 || head.depth !== 8 || head.interlace) return out;
    const raw = await inflate(concat(idat));
    const w = head.width, stride = w + 1, px = new Uint8Array(w * head.height);
    if (raw.length < stride * head.height) throw new Error("the image data is cut short");
    for (let y = 0; y < head.height; y++) {
      const kind = raw[y * stride], s = y * stride + 1, d = y * w;
      for (let x = 0; x < w; x++) {
        const a = x ? px[d + x - 1] : 0, b = y ? px[d - w + x] : 0, c = x && y ? px[d - w + x - 1] : 0;
        const pred = kind === 0 ? 0 : kind === 1 ? a : kind === 2 ? b : kind === 3 ? (a + b) >> 1 : paeth(a, b, c);
        px[d + x] = (raw[s + x] + pred) & 0xFF;
      }
      if (kind > 4) throw new Error("unknown PNG filter " + kind);
    }
    out.indexed = true;
    out.indices = px;
    return out;
  }

  // ---- Private avatars (.vwp) ----------------------------------------------------

  const step = (s) => (Math.imul(s, 0x41C64E6D) + 0x3039) >>> 0;

  function keystream(seed) {
    let s = 0x45A353BA;
    for (const b of seed) {
      if (b === 0) break;
      s = (s + (b >= 128 ? b - 256 : b)) >>> 0;
      s = ((s << 7) | (s >>> 25)) >>> 0;
    }
    s = step(s);
    return () => { s = step(s); return s & 0xFF; };
  }

  // The original V-Chat keeps one byte a letter, in the alphabet of its computer's language, and nothing
  // says which. A new password goes into the first of these that has all its letters, or else UTF-8; one
  // that is typed to open an avatar may be in any of them. python/vchatfmt/letters.py has the whole story.
  const ALPHABETS = [1252, 1251, 1250, 1253, 1254, 1255, 1256, 1257, 1258, 874].map((n) => `windows-${n}`);

  function inAlphabet(text, alphabet) {
    const high = new TextDecoder(alphabet).decode(Uint8Array.from({ length: 128 }, (_, i) => 128 + i));
    const out = [];
    for (const ch of text) {
      const code = ch.codePointAt(0), at = code < 128 ? code : high.indexOf(ch) + 128;
      if (at < 128 && code >= 128) return null;
      out.push(at);
    }
    return Uint8Array.from(out);
  }

  const same = (a, b) => a !== null && a.length === b.length && a.every((x, i) => x === b[i]);

  function passwordBytes(password) {
    if (typeof password !== "string" || !password) throw new Error("A password is 1 to 64 characters long.");
    if (/[\s\p{C}]/u.test(password)) throw new Error("Use letters, digits and symbols, with no spaces, as Avatar Wizard does.");
    const bytes = inAlphabet(password, ALPHABETS[0]) ?? inAlphabet(password, ALPHABETS[1]) ?? new TextEncoder().encode(password);
    if (bytes.length > 64) throw new Error("That password is too long for V-Chat.");
    return bytes;
  }

  function opens(password, stored) {
    return same(new TextEncoder().encode(password), stored) || ALPHABETS.some((a) => same(inAlphabet(password, a), stored));
  }

  /** The key Avatar Wizard and vchathlp.dll draw when GetTickCount() returns tick. */
  function keyFromTick(tick) {
    let s = tick >>> 0;
    const key = new Uint8Array(5);
    for (let i = 0; i < 5; i++) {
      s = (Math.imul(s, 214013) + 2531011) >>> 0;
      key[i] = ((s >>> 16) & 0x7FFF) % 254 + 1;
    }
    return key;
  }

  function randomKey() {
    const r = new Uint8Array(5);
    globalThis.crypto.getRandomValues(r);
    return r.map((b) => (b % 254) + 1);
  }

  function vwpEncode(png, password, key = randomKey()) {
    const pw = passwordBytes(password);
    const total = 1 + png.length + 7 + pw.length;
    const where = Math.floor(total / 5);
    if (where - 1 > png.length) throw new Error("The image is too small for a private avatar.");
    const out = new Uint8Array(total);
    out[0] = 1;
    out.set(key, where);
    const ks = keystream(key);
    out[where + 5] = (pw.length & 0xFF) ^ ks();
    out[where + 6] = (pw.length >> 8) ^ ks();
    pw.forEach((b, i) => { out[where + 7 + i] = b ^ ks(); });
    const seed = new Uint8Array(pw.length + 1);
    seed.set(pw);
    seed[pw.length] = key[4];
    const ps = keystream(seed);
    for (let i = 0; i < where - 1; i++) out[1 + i] = png[i] ^ ps();
    for (let i = where - 1, j = where + 7 + pw.length; i < png.length; i++, j++) out[j] = png[i] ^ ps();
    return out;
  }

  function vwpKeyBlock(data) {
    if (data.length < 8 || data[0] !== 1) throw new Error("This is not a private avatar.");
    const where = Math.floor(data.length / 5);
    const key = data.slice(where, where + 5);
    if (key.length < 5 || key.includes(0)) throw new Error("This private avatar is damaged.");
    const ks = keystream(key);
    const len = (data[where + 5] ^ ks()) | ((data[where + 6] ^ ks()) << 8);
    if (len > 64 || where + 7 + len > data.length) throw new Error("This private avatar is damaged.");
    const pw = new Uint8Array(len);
    for (let i = 0; i < len; i++) pw[i] = data[where + 7 + i] ^ ks();
    return { where, key, pw };
  }

  /** Returns {png, password}. Throws if the password is given and wrong. */
  function vwpDecode(data, password) {
    const { where, key, pw } = vwpKeyBlock(data);
    if (password !== undefined && !opens(password, pw)) throw new Error("That is not this avatar's password.");
    let stored = password;
    if (stored === undefined) {
      try { stored = new TextDecoder("utf-8", { fatal: true }).decode(pw); } catch { stored = new TextDecoder(ALPHABETS[0]).decode(pw); }
    }
    const seed = new Uint8Array(pw.length + 1);
    seed.set(pw);
    seed[pw.length] = key[4];
    const ps = keystream(seed);
    const end = where + 7 + pw.length;
    const png = new Uint8Array(data.length - 8 - pw.length);
    let j = 0;
    for (let i = 1; i < where; i++) png[j++] = data[i] ^ ps();
    for (let i = end; i < data.length; i++) png[j++] = data[i] ^ ps();
    return { png, password: stored };
  }

  function vwpSignature(data) {
    const ks = keystream(vwpKeyBlock(data).key);
    ks(); ks();
    const hi = ks();
    return (hi << 8) | ks();
  }

  // ---- World palettes (RIFF PAL) -------------------------------------------------

  function readPalette(bytes) {
    const tag = (at) => String.fromCharCode(...bytes.subarray(at, at + 4));
    if (bytes.length < 24 + 1024 || tag(0) !== "RIFF" || tag(8) !== "PAL " || tag(12) !== "data")
      throw new Error("This is not a RIFF palette (.pal).");
    const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    if (dv.getUint16(20, true) !== 0x300 || dv.getUint16(22, true) !== 256)
      throw new Error("V-Chat needs a palette of exactly 256 colours.");
    const colours = [];
    for (let i = 0; i < 256; i++) colours.push([bytes[24 + 4 * i], bytes[25 + 4 * i], bytes[26 + 4 * i]]);
    return colours;
  }

  // ---- Colour reduction ------------------------------------------------------------

  const isGreen = (r, g, b) => r === 0 && g === 255 && b === 0;

  function medianCut(colours, n) {
    const boxes = [colours];
    const stats = (box) => {
      const lo = [255, 255, 255], hi = [0, 0, 0];
      let total = 0;
      for (const c of box) {
        for (let k = 0; k < 3; k++) { if (c[k] < lo[k]) lo[k] = c[k]; if (c[k] > hi[k]) hi[k] = c[k]; }
        total += c[3];
      }
      const range = [hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]];
      const axis = range.indexOf(Math.max(...range));
      return { axis, score: range[axis] * Math.sqrt(total), total };
    };
    while (boxes.length < n) {
      let best = -1, bestScore = 0, bestStats = null;
      boxes.forEach((box, i) => {
        if (box.length < 2) return;
        const s = stats(box);
        if (s.score > bestScore) { best = i; bestScore = s.score; bestStats = s; }
      });
      if (best < 0) break;
      const box = boxes[best].sort((a, b) => a[bestStats.axis] - b[bestStats.axis]);
      let acc = 0, cut = 1;
      for (let i = 0; i < box.length - 1; i++) {
        acc += box[i][3];
        if (acc * 2 >= bestStats.total) { cut = i + 1; break; }
        cut = i + 1;
      }
      boxes.splice(best, 1, box.slice(0, cut), box.slice(cut));
    }
    return boxes.map((box) => {
      let r = 0, g = 0, b = 0, t = 0;
      for (const c of box) { r += c[0] * c[3]; g += c[1] * c[3]; b += c[2] * c[3]; t += c[3]; }
      return [Math.round(r / t), Math.round(g / t), Math.round(b / t)];
    });
  }

  /**
   * Turns twenty RGBA frames into one palette and an index strip.
   * Pixels with alpha under 128, and pure green ones, become the transparent green.
   * options.palette: a fixed 256-colour palette (a world's), else an adaptive one;
   * options.dither: Floyd-Steinberg when colours have to be reduced.
   */
  function quantize(frames, options = {}) {
    const counts = new Map();
    for (const f of frames) {
      for (let i = 0; i < f.length; i += 4) {
        if (f[i + 3] < 128 || isGreen(f[i], f[i + 1], f[i + 2])) continue;
        const key = (f[i] << 16) | (f[i + 1] << 8) | f[i + 2];
        counts.set(key, (counts.get(key) || 0) + 1);
      }
    }
    let palette, green, exact = false;
    if (options.palette) {
      palette = options.palette.map((c) => c.slice());
      green = palette.findIndex((c) => isGreen(...c));
      if (green < 0) { green = GREEN_INDEX; palette[green] = GREEN.slice(); }
    } else {
      const colours = [...counts].map(([k, n]) => [k >> 16, (k >> 8) & 255, k & 255, n]);
      let chosen;
      if (colours.length <= 255) { exact = true; chosen = colours.sort((a, b) => b[3] - a[3]).map((c) => c.slice(0, 3)); }
      else chosen = medianCut(colours, 255);
      palette = [];
      green = GREEN_INDEX;
      let next = 0;
      for (let i = 0; i < 256; i++) palette.push(i === green ? GREEN.slice() : (chosen[next++] || [0, 0, 0]));
    }
    palette.forEach((c, i) => { if (i !== green && isGreen(...c)) palette[i] = [0, 254, 0]; });

    const usable = palette.map((c, i) => i).filter((i) => i !== green);
    const cache = new Map();
    const nearest = (r, g, b) => {
      const key = (r << 16) | (g << 8) | b;
      let hit = cache.get(key);
      if (hit !== undefined) return hit;
      let best = usable[0], bestD = Infinity;
      for (const i of usable) {
        const c = palette[i], dr = c[0] - r, dg = c[1] - g, db = c[2] - b, d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (d < bestD) { bestD = d; best = i; if (d === 0) break; }
      }
      cache.set(key, best);
      return best;
    };

    const indices = new Uint8Array(WIDTH * HEIGHT);
    const dither = options.dither && !exact;
    frames.forEach((f, n) => {
      const base = n * FRAME * FRAME;
      const err = dither ? new Float32Array(FRAME * FRAME * 3) : null;
      for (let p = 0; p < FRAME * FRAME; p++) {
        const i = p * 4;
        if (f[i + 3] < 128 || isGreen(f[i], f[i + 1], f[i + 2])) { indices[base + p] = green; continue; }
        let r = f[i], g = f[i + 1], b = f[i + 2];
        if (dither) {
          r = Math.max(0, Math.min(255, Math.round(r + err[p * 3])));
          g = Math.max(0, Math.min(255, Math.round(g + err[p * 3 + 1])));
          b = Math.max(0, Math.min(255, Math.round(b + err[p * 3 + 2])));
        }
        const k = nearest(r, g, b);
        indices[base + p] = k;
        if (dither) {
          const c = palette[k], e = [r - c[0], g - c[1], b - c[2]], x = p % FRAME;
          const spread = (q, w) => {
            const j = q * 4;
            if (f[j + 3] < 128) return;
            for (let m = 0; m < 3; m++) err[q * 3 + m] += e[m] * w;
          };
          if (x + 1 < FRAME) spread(p + 1, 7 / 16);
          if (p + FRAME < FRAME * FRAME) {
            if (x > 0) spread(p + FRAME - 1, 3 / 16);
            spread(p + FRAME, 5 / 16);
            if (x + 1 < FRAME) spread(p + FRAME + 1, 1 / 16);
          }
        }
      }
    });
    return { palette, green, indices, colours: counts.size, exact };
  }

  // ---- ZIP (stored, one file) ------------------------------------------------------

  function zipOne(name, data, when = new Date()) {
    const nameBytes = new TextEncoder().encode(name);
    const crc = crc32(data);
    const time = (when.getHours() << 11) | (when.getMinutes() << 5) | (when.getSeconds() >> 1);
    const date = ((Math.max(1980, when.getFullYear()) - 1980) << 9) | ((when.getMonth() + 1) << 5) | when.getDate();
    const inUtf8 = 0x0800;                      // without it, other programs guess at the name's letters
    const local = new Uint8Array(30 + nameBytes.length);
    let v = new DataView(local.buffer);
    v.setUint32(0, 0x04034b50, true); v.setUint16(4, 20, true); v.setUint16(6, inUtf8, true);
    v.setUint16(10, time, true); v.setUint16(12, date, true);
    v.setUint32(14, crc, true); v.setUint32(18, data.length, true); v.setUint32(22, data.length, true);
    v.setUint16(26, nameBytes.length, true);
    local.set(nameBytes, 30);
    const central = new Uint8Array(46 + nameBytes.length);
    v = new DataView(central.buffer);
    v.setUint32(0, 0x02014b50, true); v.setUint16(4, 20, true); v.setUint16(6, 20, true); v.setUint16(8, inUtf8, true);
    v.setUint16(12, time, true); v.setUint16(14, date, true); v.setUint32(16, crc, true);
    v.setUint32(20, data.length, true); v.setUint32(24, data.length, true); v.setUint16(28, nameBytes.length, true);
    central.set(nameBytes, 46);
    const end = new Uint8Array(22);
    v = new DataView(end.buffer);
    v.setUint32(0, 0x06054b50, true); v.setUint16(8, 1, true); v.setUint16(10, 1, true);
    v.setUint32(12, central.length, true); v.setUint32(16, local.length + data.length, true);
    return concat([local, data, central, end]);
  }

  return { FRAME, COUNT, WIDTH, HEIGHT, GREEN, GREEN_INDEX, FRAMES, EDITOR_SLOT, GESTURES, frameAt,
    crc32, deflate, inflate, isPng, encodePng8, decodePng, keystream, keyFromTick, randomKey,
    vwpEncode, vwpDecode, vwpSignature, readPalette, quantize, zipOne };
});
