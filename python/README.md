# vchatfmt

`vchatfmt` reads and writes Microsoft V-Chat 2.0's file formats. It is pure Python with no dependencies, so it can also run inside Blender. [docs/formats.md](../docs/formats.md) describes the formats themselves.

| Module | Files | What it does |
| --- | --- | --- |
| `wdb` | `world.wdb` | Reads a world into frames, meshes, lights and surfaces, and writes it back |
| `avatar` | `.png`, `.vwp` | The 20-frame avatar strip: frames, problems, contact sheets, and building a strip from frames. It also holds the gesture timings. |
| `vwp` | `.vwp` | Encodes and decodes private avatars |
| `png8` | `.png` | A small reader and writer for 8-bit palette PNGs |
| `gif` | `.gif` | Reads world textures, including damaged ones as leniently as V-Chat does, and writes 8-bit GIFs |
| `palette` | `world.pal` | Reads and writes RIFF palettes, and says why V-Chat would reject one |
| `hotlinks` | `hotlinks.txt` | Reads and writes web links and portals, with the client's own parsing rules |
| `obj` | — | Exports a world's geometry as OBJ, with a material file naming its textures |
| `image` | `.png`, `.gif` | Full-colour pictures: reads every kind of PNG and GIF, writes PNG, resizes |
| `quantize` | — | Reduces pictures to 8-bit palettes, and makes world palettes |
| `worldfolder` | world folders | Describes a whole world in words and data, and lists what V-Chat would have trouble with |
| `mapview` | — | Draws a top-down map of a world |
| `build` | world folders | Builds a world from a plain description, with no 3D tools |
| `chatproto` | — | V-Chat's IRC messages for places, avatars and gestures ([protocol.md](../docs/protocol.md)) |
| `letters` | — | Text in UTF-8 and in the code pages of 1998: which one it is, and which one to write ([protocol.md](../docs/protocol.md#letters)) |

[`openvchat_mcp`](openvchat_mcp/) serves these to AI agents over the Model Context Protocol; see [docs/agents.md](../docs/agents.md).

## How it was checked

- Every `world.wdb` we have (53 files) reads and writes back byte for byte.
- Every shipped avatar (93 files) reads without problems.
- Every `hotlinks.txt` (25 files) and every palette V-Chat accepts (26 files) round-trips.
- Its GIF reader gives the same pixels as Pillow for 825 of the 826 shipped textures; the last is cut short, and both stop where its data runs out.
- `tests/test_agents.py` covers the agent tools: pictures of every PNG kind, palettes, world descriptions and maps, the world builder (faces turned the right way, textures upright), avatars from pictures, the IRC message format, and the MCP server over standard input and output.
- The gesture table matches the bytes in `vchat20.exe` and `AvaWiz2.exe`.
- For private avatars, [`tools/vchathlp_emu.py`](../tools/vchathlp_emu.py) runs the original `vchathlp.dll` in a CPU emulator. Its encoder's output matches ours byte for byte. Its decoders open our files, and its password check accepts the right password and refuses a wrong one.

## Command line

Run these from this folder:

```
python -m vchatfmt info <files...>                 describe worlds, avatars, palettes and hotlinks; list problems
python -m vchatfmt roundtrip <world.wdb...>        check that worlds write back byte for byte
python -m vchatfmt tree <world.wdb>                list a world's frames
python -m vchatfmt obj <world.wdb> <out.obj>       export the geometry for Blender and other tools
python -m vchatfmt sheet <avatar> <out.png>        all twenty frames side by side
python -m vchatfmt split <avatar> <folder>         twenty PNGs, one per frame
python -m vchatfmt join <folder> <out.png|.vwp>    an avatar from twenty 128 x 128 PNGs sharing one palette
python -m vchatfmt lock <avatar.png> <out.vwp> --password P
python -m vchatfmt unlock <avatar.vwp> <out.png> --password P
```

`unlock` needs the avatar's password, as V-Chat does.

## Library

```python
from vchatfmt import wdb, avatar

world = wdb.load("world.wdb")
print(world.background, len(world.walls), world.textures())
spinner = world.find("spin0100")
world.save("copy.wdb")

av = avatar.load("Duggan.png")
print(av.problems())                    # [] when V-Chat will take it
avatar.save_vwp(av, "Duggan.vwp", "secret")
```

## Tests

```
python -m unittest discover -s tests
```

These tests need no V-Chat files. To also check against your own copies, point `OPENVCHAT_ORIGINALS` at a folder that holds them: a V-Chat installation, an unpacked installer, or the output of `tools/extract_originals.sh`. The private-avatar check also needs `pip install unicorn`.

```
OPENVCHAT_ORIGINALS=/path/to/V-Chat python -m unittest discover -s tests
```
