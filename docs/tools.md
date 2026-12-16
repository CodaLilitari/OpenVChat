# Companion tools

V-Chat 2.0 shipped with two content tools: Avatar Wizard, to make avatars, and V-Chat Author, to make worlds. Microsoft also wrote a content guide, the V-Chat SDK. This page surveys the tools. The file formats they read and write are in [formats.md](formats.md).

This survey was done on 15 December 2026. Everything here comes from static analysis: PE headers, imports, resources, strings, and Ghidra 12.2's auto-analysis and decompiler. Nothing has been run yet. Symbol maps are in [`../symbols/`](../symbols/), and the files' sources and hashes are in [sources.md](sources.md).

| Tool | File and version | Built | Code | What it does |
| --- | --- | --- | --- | --- |
| Avatar Wizard 2.0 | `AvaWiz2.exe` 2.00.00.0108 | 19 June 1997, Visual C++ 4.2, MFC 4.2 | 301 functions, 54 KB | Builds avatars from images and saves them as public `.png` or password-protected `.vwp` files |
| V-Chat Author 1.1 | `author11.exe` 1.10.0005 | 30 June 1997, Visual C++ 4.2, MFC 4.2 | 596 functions, 108 KB | Imports 3D Studio models, previews them, sets cameras and height limits, and saves `.wdb` worlds |

Function counts are Ghidra's, not counting import thunks. Ghidra names the exception-unwind stubs in the client's Visual C++ 5.0 modules, and those counts leave them out. In these Visual C++ 4.2 tools it does not name them, so any such stubs are counted. The Museum installer and the archive.org installers `avawiz.exe` and `MSAUTH11.exe` contain the same two files.

## Avatar Wizard 2.0

### What it is made of

- **Imaging:** LEADTOOLS 7 by LEAD Technologies (`LTKRN70N.DLL`, `LTFIL70N.DLL`, `LTIMG70N.DLL`, `LTTWN70N.DLL` and the `lf*70n.dll` format filters). It handles image loading and saving, the effects and TWAIN scanner input. This is third-party code; OpenVChat will not use it.
- **Codec:** its own copy of the private-avatar codec, with the same seed and constants as `vchathlp.dll`. It does not load `vchathlp.dll`.
- **Settings:** an App Paths entry (`Software\Microsoft\Windows\CurrentVersion\App Paths\AvaWiz2.exe`). An image library is kept as numbered bitmaps (`lib%d.bmp`) with thumbnails (`thm%d.bmp`).

### What it does

These details are read from its menus, dialogs and string table:

- **Avatars:** New, Open, Save, Save As and Export. Public avatars save as `.png`, private ones as `.vwp`.
- **Image library:** load an image, a directory of images, or an existing avatar, or capture from a TWAIN device.
- **Images it reads:** BMP, EPS, GIF, JPEG and JFIF, Kodak PhotoCD, Macintosh PICT, PNG, Photoshop 3.0, Targa, TIFF and Windows Metafile.
- **Editing:** cut, copy and paste; crop (a crop tool comes up for any image that is not 128 × 128); flip vertical and horizontal; invert colours; mosaic of 2 to 5 pixels.
- **Palette:** use the default, use a custom one, or load a `.pal` file. It warns when a palette lacks the transparent green.
- **Frames:** an editor with twenty frame slots. It lays them out in a different order from the file; see [formats.md](formats.md#avatars).
- **Preview:** a gesture preview window. Ctrl+1 to Ctrl+7 play the seven gestures (wave, smile, flirt, shrug, sad, angry, silly). After eight seconds without a gesture, it plays an idle, alternating the two idles.
- **Passwords:** a password protects a private avatar. It may not contain a space and must be at least one character long.

### Where the code is

All addresses are in 2.0.0.108.

| Address | Role |
| --- | --- |
| `0x00407680` | Seeds the keystream from a string |
| `0x004076c0` | Advances the keystream by one step |
| `0x004078d0` | Reads a private avatar's key block |
| `0x00407b50` | Opens a private avatar |
| `0x00407cb0` | Reads and decodes payload bytes, stepping over the key block |
| around `0x00407380` | Writes a private avatar. Ghidra did not find this as a function; it seeds `srand` from `GetTickCount` and draws the five key bytes with `rand`. |
| `0x0040cfd0`, `0x0040d050` | Gesture preview playback and idle timer |
| data at `0x00413068` | The table that maps file frames to editor slots |
| data at `0x00413188` | The twelve gesture timelines |

## V-Chat Author 1.1

### What it is made of

- **3D Studio import:** Autodesk's 3D Studio File Toolkit, linked in statically; its error strings, such as `ERR_WRONG_OBJECT`, are in the binary. This is third-party code; OpenVChat will not use it.
- **Graphics:** Direct3D Retained Mode and DirectDraw, loaded at run time (`d3drm.dll`, `ddraw.dll`), for its preview. It has options for hardware acceleration and the colour model.
- **Settings:** under `HKCU\Software\Microsoft\V-Chat Author\1.1` (recent world files, main window, world defaults). It finds V-Chat through App Paths entries for `vchat.exe` and `vchat11.exe`. Its default palette is `vwpal-ie.pal`.
- **Platform:** it requires Windows NT 4.0 or later, by its own message. Its version resource says "doncr beta build".

### What it does

These details are read from its menus and string table:

- **Files:** Open, Save and Save As `.wdb`; Import Graphics (3D Studio `.3ds`); Import Audio; world options. Version 1.1 reads only `.3ds` and `.wdb`. The 1995 SDK's Author also imported VRML 1.0 and SoftImage.
- **World:** scale the world; set the background colour.
- **Cameras:** set or go to the entry point and the overview point; clear them; go to the origin.
- **Collision:** turn collision detection on or off; set or go to the minimum and maximum heights.
- **View:** wireframe, flat shaded and RGB mode.
- **Missing textures:** a dialog to browse for the file, ignore it, or ignore it from then on.
- **Names it uses:** lights get names like `omnilight_%d` and `spotlight_%d`. It writes the entry camera as `avatar` and the overview camera as `camera1`. When it saves a world, it turns objects named `SPIN…` into spinning frames, `_CD…` into walls, `_CDYMAX` and `_CDYMIN` into height limits, and `WIRE…` into wireframe meshes. See [formats.md](formats.md#object-names-with-a-meaning).

### Where the code is

All addresses are in 1.10.0005.

| Address | Role |
| --- | --- |
| `0x004092c8` | Reads a `.wdb`: checks the `WDBV` stamp and version 4, then reads the background colour, the walls and the height limits (`0x00404cf7`) |
| `0x0040a700` | Writes a `.wdb`: stamp, version, background colour, walls and height limits (`0x00404e25`), then the frame tree, after adding the two cameras if they are missing |
| `0x0040a8ff` | Writes one frame and its children |
| `0x0040ada9` | Writes one mesh |
| `0x0040156a` | Turns `_CD…`, `_CDYMAX` and `_CDYMIN` objects into walls and height limits |

The `.wdb` format in [formats.md](formats.md#worldwdb) comes from this writer and from the client's reader in `vcgfx20.dll`. The Virtual Worlds 1.5 source also has a reader. It is under the Microsoft Research Source License, so OpenVChat does not use its code.

## The SDK

The V-Chat SDK 1.0 beta documentation is a 35-page Microsoft draft dated 29 November 1995 and marked "Microsoft Confidential". It was written for V-Chat 1.0 on MSN. archive.org has it as `sdk.doc`; the Museum installer has a 2023 PDF export of the same document (`sdk.pdf`). The rest of the SDK (the CD with Author 1.0, the 3D Studio templates and the avatar template) is not known to survive.

It describes:

- the world folder layout and the files in a world
- the object names that make things animate, spin or block movement
- the cameras
- the avatar template and its gesture timings
- palettes, sounds and hotlinks
- the `.vch` launch files and the client's command line

OpenVChat does not copy its text. [formats.md](formats.md) restates what it says, in our own words, next to what the 2.0 binaries show, and says where the two differ.

## Plan

The tools are separate programs, so they don't need the client's hook approach. The plan is to replace them with open tools that read and write the same files:

1. **Formats:** done. [`python/vchatfmt`](../python/) reads and writes every format, checked against the shipped files and the original `vchathlp.dll`.
2. **Avatar editor:** done. [`web/avatar-editor`](../web/avatar-editor/) runs in any browser, builds the 20-frame strip from ordinary pictures, previews the gestures, and saves `.png` and `.vwp`.
3. **World builder:** done. [`blender/`](../blender/) is a Blender add-on on top of `vchatfmt`. Blender's own importers bring in glTF, OBJ, FBX and `.3ds`. The add-on sets cameras, walls, height limits and hotlinks, writes `.wdb` and the world folder, and opens existing worlds for editing.
4. **For agents:** AI agents can describe, map, check and build worlds and make avatars through the MCP server, and drive the Blender add-on through its scripting interface. The `vchat_*` tools also put an agent in a world as an avatar; they work against test IRC servers and still await a test with the real client. See [agents.md](agents.md).
