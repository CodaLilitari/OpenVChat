/* The V-Chat avatar editor's page logic. Part of OpenVChat (Apache-2.0 with the AI Attribution Addendum). */
{
  const V = window.VChat;
  const F = V.FRAME, N = V.COUNT;
  const $ = (id) => document.getElementById(id);
  const STORE = "openvchat-avatar-editor/v1";
  const GROUPS = [["Views", [0, 1]], ["Idles", [2, 3]], ["Gestures", [4, 5, 6, 7, 8, 9, 10, 11]],
    ["Sillies", [12, 13, 14, 15, 16, 17, 18, 19]]];
  // Gesture buttons: [label, index into V.GESTURES]
  const BUTTONS = [["Happy", 2], ["Wave", 3], ["Sad", 4], ["Angry", 5], ["Shrug", 6], ["Flirt", 7],
    ["Silly 1", 8], ["Silly 2", 9], ["Silly 3", 10], ["Silly 4", 11]];
  // Keys 1-7 play what Ctrl+1-7 play in Avatar Wizard: wave, smile, flirt, shrug, sad, angry, silly.
  const KEYS = { 1: 3, 2: 2, 3: 7, 4: 6, 5: 4, 6: 5, 7: -1 };
  const IDLE_TEXT = "Idles every 8 seconds, as Avatar Wizard does. Keys 1 to 7 play gestures.";

  const S = { frames: [], sel: 0, undo: [], clip: null, tool: "none", pal: null, name: "avatar", strip: "", sample: false,
    playing: null, playStart: 0, quietSince: 0, nextIdle: 0, shown: -1, version: 0, drawn: -1 };

  const scratch = document.createElement("canvas");
  scratch.width = scratch.height = F;
  const sctx = scratch.getContext("2d", { willReadFrequently: true });

  const blank = () => new ImageData(F, F);
  const copyOf = (img) => new ImageData(new Uint8ClampedArray(img.data), F, F);
  const isEmpty = (img) => { for (let i = 3; i < img.data.length; i += 4) if (img.data[i]) return false; return true; };
  const say = (text) => { $("status").textContent = text; };

  // V-Chat has no partial transparency: alpha becomes all or nothing, and pure green is transparent.
  function solidify(d) {
    for (let i = 0; i < d.length; i += 4) {
      if (d[i + 3] < 128 || (d[i] === 0 && d[i + 1] === 255 && d[i + 2] === 0)) d[i] = d[i + 1] = d[i + 2] = d[i + 3] = 0;
      else d[i + 3] = 255;
    }
    return d;
  }

  // ---- drawing ---------------------------------------------------------------------

  let checks = null;
  function background(ctx, w, h) {
    const kind = $("bg").value;
    if (kind === "checker") {
      if (!checks) {
        checks = document.createElement("canvas");
        checks.width = checks.height = 16;
        const x = checks.getContext("2d");
        x.fillStyle = "#dcdce1"; x.fillRect(0, 0, 16, 16);
        x.fillStyle = "#b9b9c1"; x.fillRect(0, 0, 8, 8); x.fillRect(8, 8, 8, 8);
      }
      ctx.fillStyle = ctx.createPattern(checks, "repeat");
    } else ctx.fillStyle = kind === "night" ? "#1c2333" : "#00ff00";
    ctx.fillRect(0, 0, w, h);
  }

  function drawFrame(canvas, img) {
    const ctx = canvas.getContext("2d");
    ctx.imageSmoothingEnabled = false;
    background(ctx, canvas.width, canvas.height);
    sctx.putImageData(img, 0, 0);
    ctx.drawImage(scratch, 0, 0, canvas.width, canvas.height);
  }

  const tiles = [];
  function buildTiles() {
    $("frames").innerHTML = GROUPS.map(([title, ids]) => `<h2>${title}</h2><div class="tiles">${ids.map((i) =>
      `<button type="button" class="tile" id="tile${i}" aria-label="${V.FRAMES[i]}"><canvas width="128" height="128"></canvas><span>${V.FRAMES[i]}</span></button>`).join("")}</div>`).join("");
    for (let i = 0; i < N; i++) {
      tiles[i] = $("tile" + i);
      tiles[i].addEventListener("click", () => select(i));
    }
  }

  function renderTile(i) {
    drawFrame(tiles[i].querySelector("canvas"), S.frames[i]);
    tiles[i].classList.toggle("empty", isEmpty(S.frames[i]));
    tiles[i].setAttribute("aria-current", i === S.sel ? "true" : "false");
  }

  function renderBig() {
    drawFrame($("big"), S.frames[S.sel]);
    $("frameName").textContent = V.FRAMES[S.sel];
    $("frameInfo").textContent = `Frame ${S.sel} of the strip` + (isEmpty(S.frames[S.sel]) ? ", empty" : "");
    $("paste").disabled = !S.clip;
  }

  function renderAll() {
    for (let i = 0; i < N; i++) renderTile(i);
    renderBig();
  }

  function changed(ids) {
    if (S.sample) { S.sample = false; $("sampleNote").hidden = true; }
    for (const i of ids) renderTile(i);
    renderBig();
    $("undo").disabled = !S.undo.length;
    S.version++;
    scheduleSave();
  }

  function select(i) {
    const old = S.sel;
    S.sel = i;
    renderTile(old);
    renderTile(i);
    renderBig();
  }

  // ---- editing ---------------------------------------------------------------------------

  function pushUndo(ids) {
    S.undo.push(ids.map((i) => [i, copyOf(S.frames[i])]));
    if (S.undo.length > 40) S.undo.shift();
    $("undo").disabled = false;
  }

  function undo() {
    const last = S.undo.pop();
    if (!last) return;
    for (const [i, img] of last) S.frames[i] = img;
    changed(last.map(([i]) => i));
    say("Undone.");
  }

  function edit(ids, fn) {
    pushUndo(ids);
    for (const i of ids) fn(S.frames[i].data, i);
    changed(ids);
  }

  const all = () => [...Array(N).keys()];

  function swap(d, a, b) {
    for (let k = 0; k < 4; k++) { const t = d[a + k]; d[a + k] = d[b + k]; d[b + k] = t; }
  }
  const flipH = (d) => { for (let y = 0; y < F; y++) for (let x = 0; x < F / 2; x++) swap(d, (y * F + x) * 4, (y * F + F - 1 - x) * 4); };
  const flipV = (d) => { for (let y = 0; y < F / 2; y++) for (let x = 0; x < F; x++) swap(d, (y * F + x) * 4, ((F - 1 - y) * F + x) * 4); };
  const invert = (d) => {
    for (let i = 0; i < d.length; i += 4) if (d[i + 3]) {
      d[i] = 255 - d[i]; d[i + 1] = 255 - d[i + 1]; d[i + 2] = 255 - d[i + 2];
      if (d[i] === 0 && d[i + 1] === 255 && d[i + 2] === 0) d[i + 1] = 254;   // pure green would vanish
    }
  };
  function mosaic(d, n) {
    for (let by = 0; by < F; by += n) for (let bx = 0; bx < F; bx += n) {
      let r = 0, g = 0, b = 0, solid = 0, cells = 0;
      for (let y = by; y < Math.min(by + n, F); y++) for (let x = bx; x < Math.min(bx + n, F); x++) {
        const i = (y * F + x) * 4;
        cells++;
        if (d[i + 3]) { r += d[i]; g += d[i + 1]; b += d[i + 2]; solid++; }
      }
      const keep = solid * 2 >= cells;
      const c = keep ? [Math.round(r / solid), Math.round(g / solid), Math.round(b / solid), 255] : [0, 0, 0, 0];
      if (keep && c[0] === 0 && c[1] === 255 && c[2] === 0) c[1] = 254;
      for (let y = by; y < Math.min(by + n, F); y++) for (let x = bx; x < Math.min(bx + n, F); x++) d.set(c, (y * F + x) * 4);
    }
  }

  function keyOut(x, y) {
    const src = S.frames[S.sel].data, p = (y * F + x) * 4;
    if (!src[p + 3]) return say("That spot is already transparent.");
    const r = src[p], g = src[p + 1], b = src[p + 2], tol = +$("tol").value, limit = tol * tol * 3;
    let count = 0;
    edit($("keyAll").checked ? all() : [S.sel], (d) => {
      for (let i = 0; i < d.length; i += 4) {
        if (!d[i + 3]) continue;
        const dr = d[i] - r, dg = d[i + 1] - g, db = d[i + 2] - b;
        if (dr * dr + dg * dg + db * db <= limit) { d[i] = d[i + 1] = d[i + 2] = d[i + 3] = 0; count++; }
      }
    });
    say(`${count} pixels are transparent now.`);
  }

  function hexColour(hex) {
    const n = parseInt(hex.slice(1), 16);
    return [n >> 16, (n >> 8) & 255, n & 255];
  }

  function dab(x, y) {
    const d = S.frames[S.sel].data, rad = +$("size").value / 2;
    const [r, g, b] = hexColour($("colour").value);
    const clear = S.tool === "erase" || (r === 0 && g === 255 && b === 0);
    for (let yy = Math.floor(y - rad); yy <= Math.ceil(y + rad); yy++) {
      for (let xx = Math.floor(x - rad); xx <= Math.ceil(x + rad); xx++) {
        if (xx < 0 || yy < 0 || xx >= F || yy >= F || (xx - x) ** 2 + (yy - y) ** 2 > rad * rad) continue;
        d.set(clear ? [0, 0, 0, 0] : [r, g, b, 255], (yy * F + xx) * 4);
      }
    }
  }

  function framePoint(e, canvas) {
    const box = canvas.getBoundingClientRect();
    return [Math.floor((e.clientX - box.left) / box.width * F), Math.floor((e.clientY - box.top) / box.height * F)];
  }

  let stroke = null;
  function bindCanvas() {
    const big = $("big");
    big.addEventListener("pointerdown", (e) => {
      if (S.tool === "none") return;
      const [x, y] = framePoint(e, big);
      if (S.tool === "key") return keyOut(x, y);
      pushUndo([S.sel]);
      stroke = [x, y];
      dab(x, y);
      renderBig();
      big.setPointerCapture(e.pointerId);
    });
    big.addEventListener("pointermove", (e) => {
      if (!stroke) return;
      const [x, y] = framePoint(e, big);
      const steps = Math.max(Math.abs(x - stroke[0]), Math.abs(y - stroke[1]), 1);
      for (let s = 1; s <= steps; s++) dab(Math.round(stroke[0] + (x - stroke[0]) * s / steps), Math.round(stroke[1] + (y - stroke[1]) * s / steps));
      stroke = [x, y];
      renderBig();
    });
    const end = () => { if (stroke) { stroke = null; changed([S.sel]); } };
    big.addEventListener("pointerup", end);
    big.addEventListener("pointercancel", end);
  }

  function setTool(tool) {
    S.tool = tool;
    for (const t of ["none", "key", "erase", "paint"]) $("tool-" + t).setAttribute("aria-pressed", String(t === tool));
    $("toolOpts").hidden = tool === "none";
    $("tolBox").hidden = $("allBox").hidden = tool !== "key";
    $("sizeBox").hidden = tool === "none" || tool === "key";
    $("colourBox").hidden = tool !== "paint";
    $("big").style.cursor = tool === "none" ? "default" : "crosshair";
    $("big").style.touchAction = tool === "none" ? "auto" : "none";
    $("toolHint").textContent = {
      none: "Pick a tool, then tap or drag on the big frame.",
      key: "Tap a colour on the big frame to make it, and colours close to it, transparent.",
      erase: "Drag on the big frame to make pixels transparent.",
      paint: "Drag on the big frame to paint. Pure green paints transparency, as in V-Chat.",
    }[tool];
  }

  // ---- opening files ----------------------------------------------------------------------------

  async function toRGBA(bytes) {
    if (V.isPng(bytes)) {
      const p = await V.decodePng(bytes);
      if (p.indexed) {
        const out = new Uint8ClampedArray(p.width * p.height * 4);
        for (let i = 0; i < p.indices.length; i++) {
          const k = p.indices[i], c = p.palette[k] || [0, 0, 0];
          out.set([c[0], c[1], c[2], p.alpha && k < p.alpha.length ? p.alpha[k] : 255], i * 4);
        }
        return { w: p.width, h: p.height, data: out };
      }
    }
    const bmp = await createImageBitmap(new Blob([bytes]), { colorSpaceConversion: "none", premultiplyAlpha: "none" });
    const c = document.createElement("canvas");
    c.width = bmp.width;
    c.height = bmp.height;
    const ctx = c.getContext("2d", { willReadFrequently: true });
    ctx.drawImage(bmp, 0, 0);
    return { w: c.width, h: c.height, data: ctx.getImageData(0, 0, c.width, c.height).data };
  }

  function unlock(bytes) {
    return new Promise((resolve) => {
      const dlg = $("pwDlg");
      $("pwIn").value = "";
      $("pwErr").textContent = "";
      const finish = (value) => { dlg.close(); resolve(value); };
      $("pwForm").onsubmit = (e) => {
        e.preventDefault();
        try { finish(V.vwpDecode(bytes, $("pwIn").value).png); }
        catch (err) { $("pwErr").textContent = err.message; }
      };
      $("pwCancel").onclick = () => finish(null);
      dlg.oncancel = (e) => { e.preventDefault(); finish(null); };
      dlg.showModal();
      $("pwIn").focus();
    });
  }

  function fitted(img, sharp) {
    const c = document.createElement("canvas");
    c.width = img.w;
    c.height = img.h;
    c.getContext("2d").putImageData(new ImageData(img.data, img.w, img.h), 0, 0);
    const s = Math.min(F / img.w, F / img.h);
    sctx.clearRect(0, 0, F, F);
    sctx.imageSmoothingEnabled = !sharp;
    sctx.imageSmoothingQuality = "high";
    sctx.drawImage(c, (F - img.w * s) / 2, (F - img.h * s) / 2, img.w * s, img.h * s);
    return solidify(sctx.getImageData(0, 0, F, F).data);
  }

  async function openFiles(list) {
    let files = [...list];
    if (!files.length) return;
    try {
      if (files.length > 1) {
        const ids = files.slice(0, N - S.sel).map((_, k) => S.sel + k);
        const images = [];
        for (const f of files.slice(0, ids.length)) images.push(await toRGBA(new Uint8Array(await f.arrayBuffer())));
        edit(ids, (d, i) => { const img = images[i - S.sel]; d.set(fitted(img, img.w <= F && img.h <= F)); });
        say(`Put ${ids.length} pictures in ${V.FRAMES[ids[0]]} to ${V.FRAMES[ids[ids.length - 1]]}.`);
        return;
      }
      const file = files[0];
      let bytes = new Uint8Array(await file.arrayBuffer());
      if (/\.vwp$/i.test(file.name) || (bytes[0] === 1 && !V.isPng(bytes))) {
        bytes = await unlock(bytes);
        if (!bytes) return;
      }
      const img = await toRGBA(bytes);
      if (img.w === V.WIDTH && img.h === V.HEIGHT) {
        edit(all(), (d, n) => d.set(solidify(img.data.slice(n * F * F * 4, (n + 1) * F * F * 4))));
        S.name = file.name.replace(/\.[^.]+$/, "") || "avatar";
        say(`Opened ${file.name}. Undo brings back what was here before.`);
      } else if (img.w === F && img.h === F) {
        edit([S.sel], (d) => d.set(solidify(img.data)));
        say(`Put ${file.name} in ${V.FRAMES[S.sel]}.`);
      } else openCrop(img, S.sel);
    } catch (err) {
      say(`Could not open that file: ${err.message}`);
    }
  }

  // ---- crop dialog ------------------------------------------------------------------------------

  const C = { src: null, w: 0, h: 0, s: 1, ox: 0, oy: 0, min: 0.01, max: 8, target: 0, drag: null };

  function setScale(s) {
    s = Math.max(C.min, Math.min(C.max, s));
    const mid = F / 2;
    C.ox = mid - (mid - C.ox) * s / C.s;
    C.oy = mid - (mid - C.oy) * s / C.s;
    C.s = s;
    $("zoom").value = String(Math.round(1000 * Math.log(s / C.min) / Math.log(C.max / C.min)));
    drawCrop();
  }

  function centre(s) {
    C.s = s;
    C.ox = (F - C.w * s) / 2;
    C.oy = (F - C.h * s) / 2;
    setScale(s);
  }

  function drawCrop() {
    const cv = $("cropView"), ctx = cv.getContext("2d"), k = cv.width / F;
    background(ctx, cv.width, cv.height);
    ctx.imageSmoothingEnabled = !$("sharp").checked;
    ctx.imageSmoothingQuality = "high";
    ctx.drawImage(C.src, C.ox * k, C.oy * k, C.w * C.s * k, C.h * C.s * k);
  }

  function openCrop(img, target) {
    const c = document.createElement("canvas");
    c.width = img.w;
    c.height = img.h;
    c.getContext("2d").putImageData(new ImageData(img.data, img.w, img.h), 0, 0);
    Object.assign(C, { src: c, w: img.w, h: img.h, target, s: 1 });
    const fit = Math.min(F / img.w, F / img.h), fill = Math.max(F / img.w, F / img.h);
    C.min = fit / 4;
    C.max = Math.max(fill * 4, 8);
    $("sharp").checked = img.w <= F && img.h <= F;
    $("cropDlg").showModal();
    centre(fill);
  }

  function bindCrop() {
    const cv = $("cropView");
    cv.addEventListener("pointerdown", (e) => { C.drag = [e.clientX, e.clientY]; cv.setPointerCapture(e.pointerId); });
    cv.addEventListener("pointermove", (e) => {
      if (!C.drag) return;
      const k = F / cv.getBoundingClientRect().width;
      C.ox += (e.clientX - C.drag[0]) * k;
      C.oy += (e.clientY - C.drag[1]) * k;
      C.drag = [e.clientX, e.clientY];
      drawCrop();
    });
    const end = () => { C.drag = null; };
    cv.addEventListener("pointerup", end);
    cv.addEventListener("pointercancel", end);
    cv.addEventListener("wheel", (e) => { e.preventDefault(); setScale(C.s * (e.deltaY < 0 ? 1.1 : 1 / 1.1)); }, { passive: false });
    $("zoom").addEventListener("input", () => setScale(C.min * (C.max / C.min) ** ($("zoom").value / 1000)));
    $("cropFit").addEventListener("click", () => centre(Math.min(F / C.w, F / C.h)));
    $("cropFill").addEventListener("click", () => centre(Math.max(F / C.w, F / C.h)));
    $("sharp").addEventListener("change", drawCrop);
    $("cropCancel").addEventListener("click", () => $("cropDlg").close());
    $("cropOk").addEventListener("click", () => {
      sctx.clearRect(0, 0, F, F);
      sctx.imageSmoothingEnabled = !$("sharp").checked;
      sctx.imageSmoothingQuality = "high";
      sctx.drawImage(C.src, C.ox, C.oy, C.w * C.s, C.h * C.s);
      const data = solidify(sctx.getImageData(0, 0, F, F).data);
      $("cropDlg").close();
      edit([C.target], (d) => d.set(data));
      say(`Put the picture in ${V.FRAMES[C.target]}.`);
    });
  }

  // ---- saving ---------------------------------------------------------------------------------

  let dlPromise = null;
  const inClaude = () => !!(window.claude && typeof window.claude.use === "function");
  function downloads() {
    if (!dlPromise) dlPromise = inClaude() ? Promise.resolve(window.claude.use("downloads")).catch(() => null) : Promise.resolve(null);
    return dlPromise;
  }

  async function deliver(filename, bytes) {
    if (!inClaude()) {
      const url = URL.createObjectURL(new Blob([bytes], { type: "application/octet-stream" }));
      const a = document.createElement("a");
      a.href = url;
      a.download = filename;
      document.body.append(a);
      a.click();
      a.remove();
      setTimeout(() => URL.revokeObjectURL(url), 10000);
      return `Saved ${filename}.`;
    }
    const dl = await downloads();
    if (!dl) throw new Error("Saving files isn't available in this view. Open the editor from the OpenVChat repository to save.");
    // This viewer saves only common file types, so a private avatar travels inside a ZIP.
    const zipped = filename.endsWith(".vwp");
    try {
      await dl.save({ filename: zipped ? filename + ".zip" : filename, data: zipped ? V.zipOne(filename, bytes) : bytes });
    } catch (err) {
      if (err && err.code === "declined") return "Not saved.";
      throw new Error(err && err.message ? err.message : "The file could not be saved.");
    }
    return zipped ? `Saved ${filename}.zip. Unzip it to get ${filename}.` : `Saved ${filename}.`;
  }

  function countColours() {
    const seen = new Set();
    for (const f of S.frames) {
      const d = f.data;
      for (let i = 0; i < d.length; i += 4) if (d[i + 3]) seen.add((d[i] << 16) | (d[i + 1] << 8) | d[i + 2]);
    }
    return seen.size;
  }

  function radio(name) {
    return document.querySelector(`input[name=${name}]:checked`).value;
  }

  function openSave() {
    $("fname").value = S.name;
    $("saveErr").textContent = "";
    $("pwNew").value = "";
    $("pwBox").hidden = radio("kind") !== "vwp";
    const empty = S.frames.map((f, i) => (isEmpty(f) ? V.FRAMES[i] : null)).filter(Boolean);
    const colours = countColours();
    $("saveInfo").textContent = (colours <= 255 ? `${colours} colours, kept exactly. ` : `${colours} colours, reduced to 255. `) +
      (empty.length ? `Empty, so fully transparent: ${empty.join(", ")}.` : "All twenty frames are drawn.");
    $("saveDlg").showModal();
  }

  function bindSave() {
    for (const r of document.querySelectorAll("input[name=kind]")) r.addEventListener("change", () => { $("pwBox").hidden = radio("kind") !== "vwp"; });
    $("palLoad").addEventListener("click", () => $("palPicker").click());
    $("palPicker").addEventListener("change", async () => {
      const file = $("palPicker").files[0];
      $("palPicker").value = "";
      if (!file) return;
      try {
        S.pal = V.readPalette(new Uint8Array(await file.arrayBuffer()));
        $("palLoad").textContent = `${file.name} loaded`;
        document.querySelector("input[name=pal][value=world]").checked = true;
        $("saveErr").textContent = "";
      } catch (err) {
        $("saveErr").textContent = err.message;
      }
    });
    $("saveCancel").addEventListener("click", () => $("saveDlg").close());
    $("saveForm").addEventListener("submit", async (e) => {
      e.preventDefault();
      const kind = radio("kind");
      const name = ($("fname").value.trim().replace(/\.(png|vwp)$/i, "").replace(/[^\p{L}\p{M}\p{N}\p{Extended_Pictographic}\u200D _.-]+/gu, "") || "avatar").slice(0, 80);
      try {
        if (radio("pal") === "world" && !S.pal) throw new Error("Load a world palette (.pal) first, or choose the best colours.");
        $("saveGo").disabled = true;
        $("saveErr").textContent = "Building…";
        const q = V.quantize(S.frames.map((f) => f.data), { palette: radio("pal") === "world" ? S.pal : null, dither: $("dither").checked });
        const png = await V.encodePng8(V.WIDTH, V.HEIGHT, q.indices, q.palette);
        const bytes = kind === "vwp" ? V.vwpEncode(png, $("pwNew").value) : png;
        const message = await deliver(`${name}.${kind}`, bytes);
        S.name = name;
        scheduleSave();
        $("saveDlg").close();
        say(message);
      } catch (err) {
        $("saveErr").textContent = err.message;
      } finally {
        $("saveGo").disabled = false;
      }
    });
  }

  // ---- preview ---------------------------------------------------------------------------------

  function play(index) {
    if (index < 0) index = 8 + Math.floor(Math.random() * 4);
    S.playing = V.GESTURES[index];
    S.playStart = performance.now();
    $("playing").textContent = `${S.playing.name}: ${S.playing.steps[S.playing.steps.length - 1][0] / 1000} seconds`;
  }

  function tick(now) {
    let frame = $("back").checked ? 1 : 0;
    if (S.playing) {
      const t = now - S.playStart, end = S.playing.steps[S.playing.steps.length - 1][0];
      if (t >= end) {
        S.playing = null;
        S.quietSince = now;
        $("playing").textContent = IDLE_TEXT;
      } else frame = V.frameAt(S.playing, t);
    } else if ($("idle").checked && !$("back").checked && now - S.quietSince > 8000) {
      play(S.nextIdle);
      S.nextIdle = 1 - S.nextIdle;
    }
    if (frame !== S.shown || S.drawn !== S.version) {
      drawFrame($("prev"), S.frames[frame]);
      S.shown = frame;
      S.drawn = S.version;
    }
    requestAnimationFrame(tick);
  }

  // ---- keeping work between visits --------------------------------------------------------------

  let saveTimer = 0;
  function scheduleSave() {
    clearTimeout(saveTimer);
    saveTimer = setTimeout(persist, 700);
  }

  function persist() {
    const c = document.createElement("canvas");
    c.width = F;
    c.height = V.HEIGHT;
    const ctx = c.getContext("2d");
    S.frames.forEach((f, n) => ctx.putImageData(f, 0, n * F));
    S.strip = c.toDataURL("image/png");
    try { localStorage.setItem(STORE, JSON.stringify({ strip: S.strip, name: S.name, sample: S.sample })); } catch (e) { /* storage may be off */ }
  }

  async function restore(saved) {
    const im = new Image();
    im.src = saved.strip;
    await im.decode();
    const c = document.createElement("canvas");
    c.width = F;
    c.height = V.HEIGHT;
    const ctx = c.getContext("2d", { willReadFrequently: true });
    ctx.drawImage(im, 0, 0);
    S.frames = all().map((n) => new ImageData(solidify(ctx.getImageData(0, n * F, F, F).data), F, F));
    S.name = typeof saved.name === "string" ? saved.name : "avatar";
    S.sample = saved.sample === true;
    S.strip = saved.strip;
  }

  // ---- the sample avatar ------------------------------------------------------------------------

  // Pip, an original character drawn for this editor: one pose per frame.
  const POSES = [
    {}, { back: true }, { eyes: "closed" }, { look: 3 }, { mouth: "grin", blush: true },
    { arm: [52, -88], mouth: "smile" }, { arm: [40, -96], mouth: "smile" },
    { mouth: "frown", brows: "sad", tear: true }, { mouth: "grit", brows: "angry", tint: "#ff7043", steam: true },
    { arms: "out", brows: "up", mouth: "flat" }, { eyes: "wink", mouth: "smile", blush: true },
    { eyes: "wink", mouth: "smile", blush: true, heart: true }, { mouth: "tongue" }, { mouth: "tongue", eyes: "cross" },
    { sx: 1.2, sy: 0.82, mouth: "o" }, { sx: 0.84, sy: 1.16, mouth: "o" }, { tilt: -0.32, mouth: "grin" },
    { tilt: 0.32, mouth: "grin" }, { dy: 5, sy: 0.9, mouth: "smile" }, { dy: -16, mouth: "grin", jump: true },
  ];

  function drawPip(ctx, o) {
    const ink = "#2b1d14", skin = o.tint || "#ffa62b";
    const ell = (x, y, rx, ry, fill, line, rot = 0) => {
      ctx.beginPath();
      ctx.ellipse(x, y, rx, ry, rot, 0, Math.PI * 2);
      if (fill) { ctx.fillStyle = fill; ctx.fill(); }
      if (line) { ctx.lineWidth = line; ctx.strokeStyle = ink; ctx.stroke(); }
    };
    const limb = (x1, y1, x2, y2) => {
      ctx.lineCap = "round";
      ctx.strokeStyle = ink; ctx.lineWidth = 13;
      ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.stroke();
      ctx.strokeStyle = skin; ctx.lineWidth = 8; ctx.stroke();
    };
    const path = (width, fill, draw) => {
      ctx.beginPath(); draw();
      if (fill) { ctx.fillStyle = fill; ctx.fill(); }
      if (width) { ctx.lineWidth = width; ctx.strokeStyle = ink; ctx.lineCap = "round"; ctx.stroke(); }
    };
    ctx.save();
    ctx.translate(64, 120 + (o.dy || 0));
    ctx.rotate(o.tilt || 0);
    ctx.scale(o.sx || 1, o.sy || 1);
    ell(-17, -5, 12, 6, ink);
    ell(17, -5, 12, 6, ink);
    if (o.arms === "out") { limb(-30, -48, -54, -60); limb(30, -48, 54, -60); }
    else if (!o.arm) { limb(-32, -40, -42, -20); limb(32, -40, 42, -20); }
    else limb(-32, -40, -42, -20);
    path(3, "#4caf50", () => { ctx.moveTo(0, -86); ctx.quadraticCurveTo(-2, -100, 8, -106); ctx.quadraticCurveTo(14, -96, 0, -86); });
    ell(0, -47, 37, 41, skin, 3);
    if (o.arm) limb(30, -52, o.arm[0], o.arm[1]);
    if (o.back) {
      ell(0, -40, 20, 18, "#ffbf5e");
      path(3, null, () => { ctx.moveTo(-6, -14); ctx.quadraticCurveTo(0, -6, 6, -14); });
      ctx.restore();
      return;
    }
    ell(0, -34, 24, 21, "#ffe0a3");
    const eye = (x, kind) => {
      if (kind === "closed") return path(3, null, () => { ctx.moveTo(x - 8, -58); ctx.quadraticCurveTo(x, -52, x + 8, -58); });
      ell(x, -60, 8, 10, "#ffffff", 2);
      const px = kind === "cross" ? -Math.sign(x) * 3 : (o.look || 0);
      ell(x + px, -58, 4, 5, ink);
    };
    eye(-13, o.eyes === "closed" ? "closed" : o.eyes);
    eye(13, o.eyes === "closed" || o.eyes === "wink" ? "closed" : o.eyes);
    if (o.brows === "sad") { path(3, null, () => { ctx.moveTo(-20, -72); ctx.lineTo(-7, -76); ctx.moveTo(20, -72); ctx.lineTo(7, -76); }); }
    if (o.brows === "angry") { path(4, null, () => { ctx.moveTo(-21, -78); ctx.lineTo(-6, -71); ctx.moveTo(21, -78); ctx.lineTo(6, -71); }); }
    if (o.brows === "up") { path(3, null, () => { ctx.moveTo(-20, -77); ctx.quadraticCurveTo(-13, -83, -6, -77); ctx.moveTo(20, -77); ctx.quadraticCurveTo(13, -83, 6, -77); }); }
    if (o.blush) { ell(-24, -44, 6, 3.5, "#ff7aa8"); ell(24, -44, 6, 3.5, "#ff7aa8"); }
    const m = o.mouth || "smile";
    if (m === "smile") path(3, null, () => { ctx.moveTo(-10, -42); ctx.quadraticCurveTo(0, -33, 10, -42); });
    if (m === "flat") path(3, null, () => { ctx.moveTo(-8, -40); ctx.lineTo(8, -40); });
    if (m === "frown") path(3, null, () => { ctx.moveTo(-10, -36); ctx.quadraticCurveTo(0, -45, 10, -36); });
    if (m === "o") ell(0, -38, 5, 6, ink);
    if (m === "grin" || m === "tongue") {
      path(2, ink, () => { ctx.moveTo(-13, -44); ctx.quadraticCurveTo(0, -24, 13, -44); ctx.closePath(); });
      if (m === "tongue") path(2, "#ff6b8a", () => { ctx.moveTo(-6, -36); ctx.quadraticCurveTo(0, -18, 6, -36); ctx.closePath(); });
    }
    if (m === "grit") {
      path(2, "#ffffff", () => { ctx.rect(-12, -44, 24, 9); });
      path(2, null, () => { for (let x = -6; x <= 6; x += 6) { ctx.moveTo(x, -44); ctx.lineTo(x, -35); } });
    }
    if (o.tear) path(2, "#58b7ff", () => { ctx.moveTo(-17, -50); ctx.quadraticCurveTo(-23, -40, -17, -38); ctx.quadraticCurveTo(-11, -40, -17, -50); });
    ctx.restore();
    if (o.heart) {
      ctx.save();
      ctx.translate(98, 22);
      path(2, "#ff3b6b", () => { ctx.moveTo(0, 10); ctx.bezierCurveTo(-14, 0, -8, -12, 0, -4); ctx.bezierCurveTo(8, -12, 14, 0, 0, 10); });
      ctx.restore();
    }
    if (o.steam) { ell(30, 22, 7, 5, "#cfd3da", 2); ell(98, 22, 7, 5, "#cfd3da", 2); }
    if (o.jump) path(3, null, () => { for (const x of [48, 64, 80]) { ctx.moveTo(x, 112); ctx.lineTo(x, 124); } });
  }

  function drawSample() {
    const c = document.createElement("canvas");
    c.width = c.height = F;
    const ctx = c.getContext("2d", { willReadFrequently: true });
    S.frames = POSES.map((pose) => {
      ctx.clearRect(0, 0, F, F);
      drawPip(ctx, pose);
      return new ImageData(solidify(ctx.getImageData(0, 0, F, F).data), F, F);
    });
    S.name = "pip";
    S.sample = true;
  }

  // ---- wiring -----------------------------------------------------------------------------------

  function bind() {
    $("open").addEventListener("click", () => $("picker").click());
    $("load").addEventListener("click", () => $("picker").click());
    $("picker").addEventListener("change", () => { const files = [...$("picker").files]; $("picker").value = ""; openFiles(files); });
    $("save").addEventListener("click", openSave);
    $("new").addEventListener("click", () => {
      edit(all(), (d) => d.fill(0));
      S.name = "avatar";
      say("New avatar. Undo brings the old one back.");
    });
    $("undo").addEventListener("click", undo);
    $("copy").addEventListener("click", () => { S.clip = copyOf(S.frames[S.sel]); $("paste").disabled = false; say(`Copied ${V.FRAMES[S.sel]}.`); });
    $("paste").addEventListener("click", () => { if (S.clip) { edit([S.sel], (d) => d.set(S.clip.data)); say(`Pasted into ${V.FRAMES[S.sel]}.`); } });
    $("fill").addEventListener("click", () => {
      const src = S.frames[S.sel].data, ids = all().filter((i) => i !== S.sel && isEmpty(S.frames[i]));
      if (!ids.length) return say("No frame is empty.");
      edit(ids, (d) => d.set(src));
      say(`Copied ${V.FRAMES[S.sel]} into ${ids.length} empty frames.`);
    });
    $("clear").addEventListener("click", () => edit([S.sel], (d) => d.fill(0)));
    $("flipH").addEventListener("click", () => edit([S.sel], flipH));
    $("flipV").addEventListener("click", () => edit([S.sel], flipV));
    $("invert").addEventListener("click", () => edit([S.sel], invert));
    $("mosaic").addEventListener("change", () => {
      const n = +$("mosaic").value;
      $("mosaic").value = "";
      if (n) edit([S.sel], (d) => mosaic(d, n));
    });
    for (const t of ["none", "key", "erase", "paint"]) $("tool-" + t).addEventListener("click", () => setTool(t));
    $("gestures").innerHTML = BUTTONS.map(([label, g]) => `<button type="button" data-g="${g}">${label}</button>`).join("");
    for (const b of $("gestures").querySelectorAll("button")) b.addEventListener("click", () => play(+b.dataset.g));
    $("bg").addEventListener("change", () => { renderAll(); S.version++; });
    $("back").addEventListener("change", () => { S.shown = -1; });
    $("idle").addEventListener("change", () => { S.quietSince = performance.now(); });
    document.addEventListener("keydown", (e) => {
      if (e.target.closest("input, select, textarea, dialog")) return;
      const mod = e.ctrlKey || e.metaKey;
      if (mod && e.key.toLowerCase() === "z") { e.preventDefault(); undo(); }
      else if (!mod && !e.altKey && KEYS[e.key] !== undefined) play(KEYS[e.key]);
      else if (!mod && (e.key === "ArrowRight" || e.key === "ArrowLeft")) {
        if (e.target.closest(".tile") || e.target === document.body) select((S.sel + (e.key === "ArrowRight" ? 1 : N - 1)) % N);
      }
    });
    document.body.addEventListener("dragover", (e) => e.preventDefault());
    document.body.addEventListener("drop", (e) => { e.preventDefault(); openFiles(e.dataTransfer.files); });
    bindCanvas();
    bindCrop();
    bindSave();
  }

  function readStore() {
    try { return JSON.parse(localStorage.getItem(STORE) || "null"); } catch (e) { return null; }
  }

  async function start(data) {
    buildTiles();
    bind();
    setTool("none");
    if (matchMedia("(prefers-reduced-motion: reduce)").matches) $("idle").checked = false;
    const saved = data && data.strip ? data : readStore();
    let restored = false;
    if (saved && typeof saved.strip === "string" && saved.strip.startsWith("data:image/png")) {
      try { await restore(saved); restored = true; } catch (e) { restored = false; }
    }
    if (!restored) drawSample();
    $("sampleNote").hidden = !S.sample;
    renderAll();
    $("playing").textContent = IDLE_TEXT;
    S.quietSince = performance.now();
    requestAnimationFrame(tick);
    if (!S.strip) persist();
    window.claude?.hot?.snapshot?.(() => { persist(); return { strip: S.strip, name: S.name, sample: S.sample }; });
    addEventListener("pagehide", persist);
    document.addEventListener("visibilitychange", () => { if (document.visibilityState === "hidden") persist(); });
    setTimeout(() => { downloads(); }, 0);
  }

  window.claude?.hot?.ready ? window.claude.hot.ready(start) : start(window.claude?.hot?.data ?? {});
}
