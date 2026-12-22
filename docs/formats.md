# File formats

This page describes the files V-Chat 2.0 reads and writes: avatars, private avatars, and worlds. It was written on 15 December 2026 from V-Chat's own code:

- the client, `vchat20.exe` 2.0.0.220
- its graphics library, `vcgfx20.dll`
- Avatar Wizard 2.0.0.108 and V-Chat Author 1.10.0005

Where files that shipped with V-Chat exist, the findings were checked against them. Where the 1995 SDK draft says something else, this page says so. The SDK is quoted nowhere; what it says is restated in our own words.

Byte layouts are little-endian. `u8`, `u16` and `u32` are unsigned integers of 8, 16 and 32 bits. `f32` and `f64` are IEEE floats. A `str8` is a `u8` length followed by that many bytes of text, with no terminator.

## Avatars

### Public avatars (`.png`)

An avatar is one PNG image. It uses an 8-bit palette, is 128 pixels wide and 2,560 pixels tall, and holds twenty 128 × 128 frames stacked from top to bottom.

| Frame | Shows | Frame | Shows |
| --- | --- | --- | --- |
| 0 | Front (the normal view) | 10 | Flirt A |
| 1 | Back | 11 | Flirt B |
| 2 | Idle A | 12 | Silly 1 A |
| 3 | Idle B | 13 | Silly 1 B |
| 4 | Happy | 14 | Silly 2 A |
| 5 | Wave A | 15 | Silly 2 B |
| 6 | Wave B | 16 | Silly 3 A |
| 7 | Sad | 17 | Silly 3 B |
| 8 | Angry | 18 | Silly 4 A |
| 9 | Shrug | 19 | Silly 4 B |

The order was confirmed three ways:

- in contact sheets of the shipped avatars
- in Avatar Wizard's table that maps file frames to its editor
- in the gesture timelines below

Avatar Wizard's editor shows the frames in another order: Front, Back, Idle A, Idle B, Happy, Sad, Angry, Shrug, Wave A, Wave B, then frames 10 to 19 as in the file. Its table at `0x00413068` converts between the two.

**Transparency** is the colour pure green, red 0, green 255, blue 0, wherever it sits in the palette. The client keys on the colour itself: `vcgfx20.dll` (`0x1100930f`) builds each frame's mask by copying it onto a one-bit bitmap with pure green as the background colour. The shipped avatars have no `tRNS` chunk; their chunks are `IHDR`, `PLTE`, `pHYs`, `IDAT` and `IEND`. Twenty of the 22 shipped avatars keep green at palette index 116, `Brb.png` at index 1 and `Cluck.png` at index 13. The 1995 SDK puts green at one fixed index, 250. Most world palettes do keep it there (see `world.pal` below), but these avatars don't. The 22 avatars use three different palettes between them.

**Where they live:** the client takes avatars from `Worlds\<world>\Avatars` and `Shared\Avatars`. Its default avatar is `default.png`.

### Gestures

Both the 2.0 client and Avatar Wizard carry the same twelve gesture timelines: `vchat20.exe` at file offset `0x6ea60` and Avatar Wizard at `0x11b88`. Each timeline is a list of `u32` pairs (time in milliseconds, `n`), meaning "from this time, show frame 19 − `n`", and ends with the pair (0, 0). Its last real step always has `n` = 19, which returns the avatar to its front view.

| Gesture | Frames and timing in 2.0 |
| --- | --- |
| Idle A | Idle A for 1 s |
| Idle B | Idle B for 0.5 s |
| Happy | Happy for 4 s |
| Wave | Wave A and B alternate every 0.5 s, 2 s in all |
| Sad | Sad for 5 s |
| Angry | Angry for 5 s |
| Shrug | Shrug for 2 s |
| Flirt | Flirt A for 0.5 s, then Flirt B until 3.5 s |
| Silly 1 | Silly 1 A for 0.5 s, then Silly 1 B until 3.5 s |
| Silly 2 | A and B alternate every 0.125 s, 2 s in all |
| Silly 3 | A and B alternate every 0.25 s, 2 s in all |
| Silly 4 | A and B alternate every 0.5 s, 3 s in all |

The 1995 SDK describes different timings in places:

- Flirt B holds for 4 s.
- Every silly lasts 3 s.
- Silly 1 alternates every half second, while Silly 4 holds A and then B. That is the reverse of what 2.0 does.

The SDK also times the idles: Idle A every 30 s, Idle B every 10 s. The 2.0 client sets its idle timing through `IVCAvatar::SetIdleGestures` (minimum and maximum period); the values it passes have not been read yet. Avatar Wizard's preview plays an idle after 8 s without a gesture, alternating A and B.

### Private avatars (`.vwp`)

A private avatar is the same PNG, scrambled and locked with a password. Avatar Wizard writes them; `vchathlp.dll` contains the same code for the client. This layout comes from Avatar Wizard's reader (`0x004078d0`, `0x00407b50`, `0x00407cb0`) and its writer.

**Keystream.** One 32-bit state:

1. **Seed** from a string: start at `0x45A353BA`. For each character, taken as a signed byte, add it to the state and rotate the state left by 7 bits. After the last character, take one step.
2. **Step:** state = state × `0x41C64E6D` + `0x3039`, modulo 2³². Each keystream byte is the low byte of the state after a step.

**Layout.** Let `S` be the file's total size and `P` the password's length.

| Where | What |
| --- | --- |
| offset 0 | the byte `0x01` |
| offset `S / 5` (rounded down) | the key block, `P` + 7 bytes, described below |
| the rest | the PNG, scrambled, in two parts: from offset 1 up to the key block, and from the end of the key block to the end of the file |

The key block:

| Bytes | What |
| --- | --- |
| 5 | the key, in the clear. Each byte is 1 to 254; Avatar Wizard draws them with `rand()` after `srand(GetTickCount())`. |
| 2 | `P`, a `u16`, scrambled |
| `P` | the password, scrambled |

- **Key block:** seed the keystream from the five key bytes taken as a string. Unscramble the two length bytes and then the password, each by XOR with the next keystream byte.
- **PNG:** seed a fresh keystream from the password followed by the fifth key byte. XOR each PNG byte with the next keystream byte, in file order, skipping over the key block. The PNG is `S` − `P` − 8 bytes long.
- **Password:** at least one character, with no spaces. It is stored in the file itself, in the letters of the computer that made it (see [Letters](#letters)); the program compares what the user types with it. The scrambling hides the image from casual copying, but it is not encryption.

None of the archives we have contain a real `.vwp`, so the layout was checked against V-Chat's own code instead. [`tools/vchathlp_emu.py`](../tools/vchathlp_emu.py) runs `vchathlp.dll` in a CPU emulator. For every shipped avatar:

- its encoder's output matches ours byte for byte, given the same key
- its decoders open our files
- its password check accepts the right password and refuses a wrong one

Avatar Wizard's own reader and writer have only been read, not run. They follow the same layout.

Two more details from `vchathlp.dll`:

- **Signature.** It derives a 16-bit signature from the key: seed a keystream from the five key bytes, skip two keystream bytes, and take the third × 256 + the fourth. Exports #1, #2 and #6 return it. What the client uses it for is not known yet.
- **Small images.** The PNG must be long enough to reach the key block's offset. With a tiny image and a long password, the original encoder reads past the end of the image. Real avatars are far larger than that.

## Letters

The original programs keep one byte a letter, in the code page of the Windows they run on, and no file says which that was: 1252 in the West, 1251 where Cyrillic is written. OpenVChat's tools read a text as UTF-8 if it is valid UTF-8, and otherwise tell 1252 and 1251 apart by its words; [protocol.md](protocol.md#letters) says how. What they write:

| Text | Written in |
| --- | --- |
| Names of objects, textures and links, addresses, descriptions, `about.txt` | the first of CP1252, CP1251 and UTF-8 from which the same text is read back. An original V-Chat shows the first two properly on a Windows of that language. |
| Passwords of private avatars | the first of the same three that has the letters. Nobody has to read them back, only to type them again, so the tools accept a password if it gives the file's bytes in any of the old code pages or in UTF-8. The original `vchathlp.dll` accepts it if it gives them in the code page of its computer. |
| Channels of portals | UTF-8 beyond English. To a server a channel is its bytes, so files that have them in an old code page keep them, and that is what is joined. |
| Files and folders | whatever the computer uses. Names are compared without regard to capitals, beyond English too. |

## Worlds

### Folders

The client keeps each world in its own folder, with a shared folder for things every world can use:

```
<V-Chat folder>\
  Worlds\<world>\
    Data\       world.wdb, world.pal, hotlinks.txt, about.txt
    Images\     textures (.gif)
    Sounds\     sound.htm and its .wav files
    Avatars\    avatars only this world offers
  Shared\
    Avatars\    avatars every world offers
    Images\     textures every world can use
    Sounds\
  Cache\
```

| File | Needed | What it is |
| --- | --- | --- |
| `Data\world.wdb` | yes | the 3D scene; see below |
| `Data\world.pal` | no | the world's 8-bit palette: a RIFF `PAL ` file. The client accepts only version `0x300` with exactly 256 entries, and leaves the first and last ten to Windows' system colours. Most shipped palettes keep pure green at index 250, as the SDK says; six keep it elsewhere. Two in the Museum installer (Hanami and Help) are not palettes at all, so the client rejects them. |
| `Data\hotlinks.txt` | no | web links and portals; see below |
| `Data\about.txt` | no | plain text for the client's "about this world" box; the client reads up to 2 KB of it |
| `Images\*.gif` | — | textures. The SDK requires sides that are powers of two (64, 128, 256 and so on) and asks for 256 × 256 or smaller. The client takes a texture as it is when its width, and the height of each animation frame, are powers of two from 16 to 512; otherwise it resamples it. One colour is transparent: a GIF's own transparency entry if it has one (only HutchSpace's `hvending.gif` does), else pure green if any pixel uses it (`0x11003954`). |
| `Sounds\sound.htm` | no | the world's sounds; see below |

The 1995 SDK also lists `world.txt`, a welcome message. No 2.0 binary names that file.

### `world.wdb`

`world.wdb` is a Direct3D Retained Mode scene saved with MFC's `CArchive`. This description comes from the client's reader in `vcgfx20.dll` (`0x1100e596` and the functions it calls) and Author's writer (`0x0040a700`). A walker that follows it, [`tools/wdb_walk.py`](../tools/wdb_walk.py), reads all 53 `world.wdb` files we have to their last byte, with nothing left over. The 53 are the 30 in the Museum installer and 23 in the original release archives. The reader in the V-Worlds 1.5 source agrees with this layout; OpenVChat does not use its code.

Coordinates follow Direct3D: y is up, and the ground is the x–z plane. The client tests each move against the walls in the x–z plane and clamps y between the two height limits (`0x110018af`).

**Header**

| Type | Field |
| --- | --- |
| 4 bytes | the stamp `WDBV` |
| `u32` | version, always 4 |
| `u32` | background colour, `0xAARRGGBB` with alpha `FF` |
| `u16` | number of walls, `W` |
| `W` × 4 `f64` | each wall: its two end points on the ground, x1, z1, x2, z2 |
| `f64` | the highest an avatar may go (y) |
| `f64` | the lowest an avatar may go (y) |
| frame | the root frame, which holds everything else |

**Frame** (recursive)

| Type | Field |
| --- | --- |
| `str8` | name. The client lower-cases it. The root frame's name is empty. |
| 16 `f32` | 4 × 4 transform relative to the parent frame, in Direct3D's row-vector order. It can hold shear: Compass and homespace 1.1 have frames whose axes are not at right angles, where a parent's uneven scale was folded into a turned child. |
| 3 `f32` | velocity |
| 3 `f32` | rotation axis |
| `f32` | rotation angle per update, in radians (0 for still objects) |
| `u16` + meshes | the frame's meshes |
| `u16` + lights | the frame's lights, 28 bytes each |
| `u16` + frames | child frames |

**Light** (28 bytes)

| Type | Field |
| --- | --- |
| `u16` | type: 0 ambient, 1 point, 2 spot, 3 directional, 4 parallel point (Direct3D RM's numbering) |
| 2 bytes | padding. Author leaves junk here, so readers must ignore it. |
| `u32` | colour |
| 5 `f32` | constant, linear and quadratic attenuation, penumbra, umbra |

**Mesh**

| Type | Field |
| --- | --- |
| `u16` + 3 `f32` each | vertex positions (`V` of them) |
| `u16` + 3 `f32` each | normals (may be 0) |
| `u16` | number of faces, `F` |
| `u16` + data | face data, given as a length in bytes. It is a list of `u16`s. For each face: its vertex count, then for each corner the vertex index, followed by the normal index if the mesh has normals. A count of 0 ends the list. |
| `u8` | colour source: 1 = per vertex, anything else = per face |
| `u8` | drawing quality: 0 wireframe; 1 solid, unlit; 2 solid, flat-shaded, lit; anything higher solid, Gouraud-shaded, lit. The shipped worlds use 0, 1, 3 and 4. |
| `V` × 2 `f32` | texture coordinates, one pair per vertex. `v` runs up from the bottom of the picture as you see it: the GIF and PNG loaders (`vcgfx20.dll`, `0x110027fd` and `0x11004ee8`) fill bottom-up Windows bitmaps, row by row from the last, and Direct3D takes the bitmap's first row as the texture's top. Text on the Lobby's signs only reads the right way up with this reading. |
| `V` × `u32` | vertex colours, one per vertex (used only with the per-vertex colour source) |
| `u8` + surfaces | the mesh's surface table |
| `F` × 2 `u8` | for each face: its surface number, then flags (bit 0 wraps the texture in u, bit 1 in v) |

**Surface**

| Type | Field |
| --- | --- |
| `u32` | colour |
| `str8` | texture file name, or empty. Textures are looked up in the world's `Images` folder. |
| `u8` | 1 if a material follows |
| `f32`, `f32` | only if the flag is set: a value the client ignores, then the specular power |

### Object names with a meaning

V-Chat gives a meaning to some object names. Some are handled by the client when it loads a world, and others by Author when it saves one. Matching ignores case.

| Name | Handled by | Meaning |
| --- | --- | --- |
| `avatar` | client | Entry point: where avatars appear and which way they face. Author calls it the entry camera. |
| `camera1` | client | Overview point. The SDK says that without it the overview view is unavailable. Author 1.1 adds both cameras when it saves a world; one shipped world, CartoonCity, has neither. |
| `ANIMffpp` | client | Animated texture. The texture holds `ff` frames stacked top to bottom; each is shown for `pp` hundredths of a second, looping. Example: `ANIM0410` has 4 frames at 0.1 s each. |
| `portal` + digit (`portal01` …) | client | An object avatars can walk into, to use the portal that `hotlinks.txt` gives it |
| `SPINxxxx` | Author | Author stores a spin in the frame's rotation fields: `xxxx` tenths of a degree per update. `SPIN3550` turns by −5°. If fewer than four digits follow `SPIN`, or the number is 0 or at least 3600, Author picks a random rate. The client just applies the stored rotation. |
| `_CD…` | Author | Collision object. Author turns each into one wall in the header, by our reading from its longest edge. Lodge and CartoonCity keep their collision objects as empty frames, with the meshes removed. |
| `_CDYMAX`, `_CDYMIN` | Author | Height limits. Author stores the lowest point of `_CDYMAX` and the highest point of `_CDYMIN`, scaled with the world. |
| `WIRE…` | Author | Drawn as wireframe: Author sets the mesh's quality byte to 0. The 1995 SDK does not mention this name. |

### `hotlinks.txt`

This file turns objects in the world into links. It has one hotlink per line, with fields separated by commas. The reader (`vcgfx20.dll`, `0x110101ef`) trims spaces around each field and removes every double quote. A field in quotes may therefore contain commas. The object name is matched without regard to case.

There are two kinds:

```
object,URL,address,description
object,VCHAT,server,channel,description,editable,walk-in,enabled,reach[,x,y,z,dx,dy,dz]
```

- **`URL`:** a web link. Clicking the object opens `address` in the web browser; the client writes it to an Internet shortcut, `HOTLINK.URL`, and opens that.
- **`VCHAT`:** a portal. Clicking the object takes the user to `channel` on the IRC server `server`.

| Field | Meaning |
| --- | --- |
| `description` | shown in the status bar when the pointer is over the object |
| `editable` | 1 if the owner of a homespace may change this portal. In the default homespace, the portal to the Lobby has 0 and the other four have 1. |
| `walk-in` | 1 if walking into the object also uses the portal. This works only for objects named `portal` followed by a digit, and only if the object exists. |
| `enabled` | 0 makes a click only beep. When `walk-in` and `enabled` are both 0, the status bar says the portal is disabled. |
| `reach` | how far from the object (in world units) a click still works. The shipped files use 10000. |
| `x` … `dz` | optional: where the user arrives and which way they face |

Any other type in the second field makes the reader give up and drop every hotlink in the file. Blank lines do the same.

The client can also save this file (`IVCScene::SaveHotlinks`), for homespaces. Its writer puts the six optional numbers inside one quoted field, but its own reader expects six separate fields. Positions saved that way would not be read back. This has not been tested yet; files we write should give the numbers as six plain fields.

### `sound.htm`

In 2.0, a world's sounds are not loaded by file name. `sound.htm` is a small web page holding one ActiveX object, CLSID `29C8D820-0835-11D1-BE97-0000F803A923`. `vchat20.exe` itself contains that class ID and the names of the node types, ProgIDs beginning `DSDS.1.0.MediaNode`. The page's parameters build a graph of nodes:

- `Channel` nodes, one for each event the client fires: `BACKGND01` (the world's background sound, started on entry), `COLLIDE01` (bumping into a wall), `ENTRY01` (someone arrives), `EXIT01` (someone leaves) and `PORTAL01` (taking a portal). The client also names a `TRANSITION` event.
- `URLWav` nodes, each naming one `.wav` file in the world's `Sounds` folder or `Shared\Sounds` (`song.wav`, `song2.wav`, `collide.wav`, `enter.wav`, `exit.wav`, `portal.wav` and so on), with a `CacheTime`.
- `Loop` nodes, with `Iterations:-1` to repeat forever, for background songs.
- `Mix` nodes, which play several inputs at once (DefHomespace's two background songs, for example).

Each node is a `PARAM` named `Nodes(n)`, its value a type and comma-separated `key:value` settings. Each `Connections(n)` wires an output to an input as `node:pin-node:pin`. `Shared\Sounds\Sound.htm` is the default: the four event sounds and no background.

Every shipped world's sounds are WAV files: across the 30 `sound.htm` files there are only `Channel`, `URLWav`, `Loop` and `Mix` nodes, and the sound folders hold 105 `.wav` files and nothing else. The client knows more node types (its ProgIDs name `MIDISrc`, `Reverb`, `Sequence`, `Append`, `Envelope`, `Clip`, `Speed`, `Splitter` and `Resample`), but no shipped world uses them. A replacement only has to play WAVs, loop them and mix them.

The 1995 SDK, written for V-Chat 1.0, simply had a world ship sound files with fixed names, most of them the ones above.

## Launching V-Chat

**2.0: `vchat:` links.** V-Chat 2.0 registers itself for the `vchat:` URL scheme. The client reads `vchat://server/channel` as follows:

- It strips the slashes after `vchat:`.
- The server is the part before the next `/`, and the channel the part after it.
- It adds `#` to the channel when the name does not start with `#` or `&`.

For example, `vchat://irc.example.org/V-ChatLobby` joins `#V-ChatLobby` on `irc.example.org`.

**1.0: `.vch` files.** The 1995 SDK describes `.vch` files: plain text files holding V-Chat 1.0's command-line options, which setup associates with the client. The options choose the avatar, the world, the server or MSN chat room, and the shared folder, among other things. No 2.0 binary mentions `.vch` files.
