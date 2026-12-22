# Avatar editor

An open replacement for Avatar Wizard 2.0. It runs in any modern browser, on a phone too, and needs no install or server. Your pictures never leave your device.

**Use it at https://codalilitari.github.io/OpenVChat/avatar-editor/**, or open `index.html` from this folder. Every push that changes `web/` republishes the site, after the codec tests pass (`.github/workflows/pages.yml`).

What it does:

- **Open:** public avatars (`.png`) and private ones (`.vwp`, with their password). A picture of any size goes into the selected frame through a crop step. Several pictures at once fill frames in order.
- **Frames:** all twenty, grouped as views, idles, gestures and sillies, in the order the file uses.
- **Edit:** copy and paste frames, copy a frame into every empty one, flip, invert and mosaic, as Avatar Wizard does. It also keys out a background colour, in one frame or every frame, and has an eraser, a paint brush and undo.
- **Preview:** every gesture with V-Chat 2.0's own timings, idles every 8 seconds as in Avatar Wizard's preview, and the back view. Keys 1 to 7 play the gestures that Ctrl+1 to 7 play in Avatar Wizard.
- **Save:** a public `.png` or a private `.vwp` with a password, which may be in any language, as may the file's name. Colours are kept exactly when there are 255 or fewer; otherwise they are reduced, with optional dithering, or mapped onto a world's palette (`.pal`). Pure green is the transparent colour, as in V-Chat.
- **Keeps your work** in the browser between visits.

It opens with Pip, a sample character drawn for this editor in code. No V-Chat art is included.

## Files

| File | What it is |
| --- | --- |
| `index.html` | the page |
| `app.js` | the editor |
| `codec.js` | the formats: 8-bit PNG, private avatars, RIFF palettes, colour reduction, a one-file ZIP writer. It also works in Node. |
| `tests/codec.test.mjs` | `node --test web/avatar-editor/tests/*.test.mjs`. It includes a known-answer test from the original `vchathlp.dll`. With `OPENVCHAT_ORIGINALS` set, it also checks the gesture table against `vchat20.exe` and runs your own avatars through the codec. |
| `tests/ui_check.py` | drives the editor in headless Chrome with Playwright and checks what it saves with `python/vchatfmt` |

`codec.js` follows `python/vchatfmt`, the reference implementation. Their outputs are checked against each other: a PNG and a `.vwp` saved here open in `vchatfmt`, and its encoder's output matches this one's byte for byte.

When the page runs inside Claude, saving goes through the page's download capability. That only takes common file types, so a private avatar comes inside a `.zip` there. Everywhere else, the browser saves the `.vwp` directly.
