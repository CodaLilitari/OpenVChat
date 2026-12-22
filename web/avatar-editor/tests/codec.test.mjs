// Tests for codec.js. Run: node --test web/avatar-editor/tests/
// Set OPENVCHAT_ORIGINALS to a folder of your own V-Chat files to also check against them.
import { test } from "node:test";
import assert from "node:assert/strict";
import { createRequire } from "node:module";
import { readFileSync, readdirSync, statSync } from "node:fs";
import { join } from "node:path";

const require = createRequire(import.meta.url);
const V = require("../codec.js");

// Made by the original vchathlp.dll (export #4, run in tools/vchathlp_emu.py)
// with GetTickCount() returning 1 and the password "pw".
const PAYLOAD = new TextEncoder().encode("OpenVChat test payload: not a real PNG.");
const ORIGINAL = Buffer.from(
  "01b7a15359f24eaab22ab4ef5578616069a964297a4a4fb13a3b49388a48b51948e32e16ca3f0d15b85e39ddb6474aaa0c", "hex");

test("keys follow the C runtime's rand()", () => {
  assert.deepEqual([...V.keyFromTick(1)], [42, 180, 239, 85, 120]);
});

test("private avatars match the original encoder", () => {
  assert.deepEqual(Buffer.from(V.vwpEncode(PAYLOAD, "pw", V.keyFromTick(1))), ORIGINAL);
  const { png, password } = V.vwpDecode(new Uint8Array(ORIGINAL), "pw");
  assert.deepEqual(Buffer.from(png), Buffer.from(PAYLOAD));
  assert.equal(password, "pw");
  assert.equal(V.vwpSignature(new Uint8Array(ORIGINAL)), 0x19de);
  assert.throws(() => V.vwpDecode(new Uint8Array(ORIGINAL), "nope"));
});

test("private avatar rules", () => {
  const image = new Uint8Array(300).map((_, i) => i * 7);
  for (const bad of ["", "x".repeat(65), "has space"]) assert.throws(() => V.vwpEncode(image, bad));
  const data = V.vwpEncode(image, "x".repeat(64));
  assert.deepEqual(V.vwpDecode(data).png, image);
  assert.throws(() => V.vwpEncode(new Uint8Array(4), "x".repeat(64)));
});

function sampleFrames() {
  const frames = [];
  for (let n = 0; n < 20; n++) {
    const f = new Uint8ClampedArray(128 * 128 * 4);
    for (let p = 0; p < 128 * 128; p++) {
      const x = p % 128, y = (p / 128) | 0, inside = (x - 64) ** 2 + (y - 64) ** 2 < (20 + n) ** 2;
      f.set(inside ? [(x * 2) & 255, (y * 2) & 255, n * 12, 255] : [0, 0, 0, 0], p * 4);
    }
    frames.push(f);
  }
  return frames;
}

test("colour reduction keeps transparency and stays under 256 colours", () => {
  const q = V.quantize(sampleFrames());
  assert.equal(q.palette.length, 256);
  assert.deepEqual(q.palette[q.green], [0, 255, 0]);
  assert.equal(q.palette.filter((c) => c[0] === 0 && c[1] === 255 && c[2] === 0).length, 1);
  assert.equal(q.indices[0], q.green);                          // a corner pixel is transparent
  assert.notEqual(q.indices[64 * 128 + 64], q.green);           // the middle is not
  assert.equal(V.quantize(sampleFrames(), { dither: true }).indices.length, 128 * 2560);
});

test("few colours are kept exactly", () => {
  const frames = sampleFrames().map((f) => {
    const g = new Uint8ClampedArray(f);
    for (let i = 0; i < g.length; i += 4) if (g[i + 3]) g.set([i % 3 * 40, 10, 200, 255], i);
    return g;
  });
  const q = V.quantize(frames);
  assert.ok(q.exact);
  for (let p = 0; p < 128 * 128; p++) {
    const i = p * 4;
    if (!frames[0][i + 3]) continue;
    assert.deepEqual(q.palette[q.indices[p]], [frames[0][i], frames[0][i + 1], frames[0][i + 2]]);
  }
});

test("PNG round trip", async () => {
  const q = V.quantize(sampleFrames());
  const png = await V.encodePng8(128, 2560, q.indices, q.palette);
  assert.ok(V.isPng(png));
  const back = await V.decodePng(png);
  assert.equal(back.indexed, true);
  assert.deepEqual([back.width, back.height], [128, 2560]);
  assert.deepEqual(Buffer.from(back.indices), Buffer.from(q.indices));
  assert.deepEqual(back.palette, q.palette);
});

test("passwords in any language", () => {
  const stored = (data) => { let found; for (const p of ["пароль", "clé", "κωδικός", "🖤"]) try { V.vwpDecode(data, p); found = p; } catch { /* another */ } return found; };
  for (const [password, bytes] of [["пароль", [0xEF, 0xE0, 0xF0, 0xEE, 0xEB, 0xFC]], ["clé", [0x63, 0x6C, 0xE9]], ["🖤", [0xF0, 0x9F, 0x96, 0xA4]]]) {
    const data = V.vwpEncode(PAYLOAD, password, new Uint8Array([1, 2, 3, 4, 5]));
    assert.equal(stored(data), password);
    assert.throws(() => V.vwpDecode(data, password + "x"));
    // What the original would find in the file, after the key and the length:
    const where = Math.floor(data.length / 5), ks = V.keystream([1, 2, 3, 4, 5]);
    ks(); ks();
    assert.deepEqual([...data.subarray(where + 7, where + 7 + bytes.length)].map((b) => b ^ ks()), bytes);
  }
  for (const bad of ["", "two words", "a\u200bb", "я".repeat(65)]) assert.throws(() => V.vwpEncode(PAYLOAD, bad), String(bad));
});

test("ZIP of one file", () => {
  const data = new TextEncoder().encode("hello");
  const zip = V.zipOne("a.vwp", data, new Date(2026, 11, 15, 12, 0, 0));
  const v = new DataView(zip.buffer);
  assert.equal(v.getUint32(0, true), 0x04034b50);
  assert.equal(v.getUint32(14, true), V.crc32(data));
  assert.equal(v.getUint32(zip.length - 22, true), 0x06054b50);
  assert.equal(v.getUint16(6, true) & 0x0800, 0x0800);      // its name is UTF-8
});

test("gesture table", () => {
  assert.equal(V.GESTURES.length, 12);
  const wave = V.GESTURES[3];
  assert.deepEqual([0, 250, 600, 1200, 1700, 2000].map((t) => V.frameAt(wave, t)), [0, 5, 6, 5, 6, 0]);
});

// ---- checks against your own V-Chat files -------------------------------------------

const ROOT = process.env.OPENVCHAT_ORIGINALS;
function find(dir, match, out = []) {
  for (const name of readdirSync(dir)) {
    const p = join(dir, name);
    const s = statSync(p);
    if (s.isDirectory()) find(p, match, out);
    else if (match(name.toLowerCase(), p.toLowerCase())) out.push(p);
  }
  return out;
}

test("the gesture table equals vchat20.exe's", { skip: !ROOT }, () => {
  const exe = find(ROOT, (n) => n === "vchat20.exe").map((p) => readFileSync(p))
    .find((d) => d.length === 548352);
  if (!exe) return;
  const words = [];
  for (const g of V.GESTURES) { for (const [t, f] of g.steps) words.push(t, 19 - f); words.push(0, 0); }
  const table = Buffer.from(new Uint32Array(words).buffer);
  assert.deepEqual(exe.subarray(0x6ea60, 0x6ea60 + table.length), table);
});

test("shipped avatars survive decode, colour reduction and encode unchanged", { skip: !ROOT }, async () => {
  const paths = find(ROOT, (n, p) => n.endsWith(".png") && p.includes("avatar")).slice(0, 25);
  for (const path of paths) {
    const src = await V.decodePng(new Uint8Array(readFileSync(path)));
    assert.ok(src.indexed, path);
    const frames = [];
    for (let n = 0; n < 20; n++) {
      const f = new Uint8ClampedArray(128 * 128 * 4);
      for (let p = 0; p < 128 * 128; p++) {
        const c = src.palette[src.indices[n * 128 * 128 + p]];
        f.set(c[0] === 0 && c[1] === 255 && c[2] === 0 ? [0, 0, 0, 0] : [...c, 255], p * 4);
      }
      frames.push(f);
    }
    const q = V.quantize(frames);
    const again = await V.decodePng(await V.encodePng8(128, 2560, q.indices, q.palette));
    for (let p = 0; p < 128 * 2560; p++) {
      assert.deepEqual(again.palette[again.indices[p]], src.palette[src.indices[p]], `${path} pixel ${p}`);
    }
  }
});

test("world palettes read", { skip: !ROOT }, () => {
  for (const path of find(ROOT, (n) => n === "world.pal")) {
    const bytes = new Uint8Array(readFileSync(path));
    if (String.fromCharCode(...bytes.subarray(0, 4)) !== "RIFF") continue;
    assert.equal(V.readPalette(bytes).length, 256, path);
  }
});
