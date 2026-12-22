# V-Chat worlds for Blender

A Blender add-on that opens Microsoft V-Chat 2.0 worlds and makes new ones. It replaces V-Chat Author: Blender's own importers bring in glTF, OBJ, FBX or `.3ds` models, and the add-on writes the world folder V-Chat reads.

It needs Blender 4.2 or later and has no other requirements. Its file handling is [`vchatfmt`](../python/), which reads all 53 shipped worlds to their last byte.

## Install

1. Build the zip: `python tools/build_blender_addon.py` writes `dist/vchat_worlds-<version>.zip`. It is also on the [tools page](https://codalilitari.github.io/OpenVChat/).
2. In Blender: **Edit > Preferences > Get Extensions**, then **Install from Disk** in the menu at the top right, and pick the zip.

## Open a world

**File > Import > V-Chat world (.wdb)**, then pick a world's `Data\world.wdb`. You get:

- every frame as an object, with its place in the hierarchy, its spin and its animated-texture settings
- textures from the world's `Images` folder and `Shared\Images`, with V-Chat's transparent colour made transparent
- the entry and overview cameras (`avatar` and `camera1`)
- lights. A frame that only holds a light becomes that light.
- the collision walls, as one wireframe object named *V-Chat walls*
- the background colour, height limits, ambient light, about text, palette and sounds, in the scene's **V-Chat world** settings
- hotlinks, on the objects they belong to

Blender's Z is up; V-Chat's y is. The add-on swaps the two axes both ways, so a world looks the same in Blender as in V-Chat.

## Make a world

Model as usual. Every object has a **V-Chat** panel in its Object properties, and the scene has a **V-Chat world** panel in its Scene properties.

**Roles.** Each object's role says what it becomes. *From name* (the default) follows V-Chat Author's naming, so models made for Author work unchanged:

| Role | Name that gives it | What it becomes |
| --- | --- | --- |
| Ordinary | anything else | Geometry, an empty or a light, as it is |
| Entry camera | a camera named `avatar` | Where avatars appear and which way they face |
| Overview camera | a camera named `camera1` | The overview view |
| Wall | `_CD…` | One collision wall, from the object's longest stretch along the ground |
| Walls | — | One collision wall per face or loose edge, seen from above |
| Height limit: top | `_CDYMAX…` | Avatars cannot rise above the object's lowest point |
| Height limit: bottom | `_CDYMIN…` | Avatars cannot sink below the object's highest point |
| Leave out | — | Not exported |

Cameras other than the entry and overview cameras are left out.

**Other object settings:**

- *Drawing:* unlit (most V-Chat worlds), flat lit, smooth lit, or wireframe
- *Spin:* tenths of a degree per update, as in Author's `SPINxxxx` names. 3550 turns the other way by 5°.
- *Animated texture:* how many frames are stacked top to bottom in the texture, and how long each shows. The export puts the `ANIMffpp` prefix on the name.
- *Hotlink:* a web link, or a portal to another channel. Walking into a portal works only for objects named `portal` and a digit, such as `portal01`.

**Materials.** A material's first Image Texture node is its texture. Without one, its viewport display colour is the object's colour. Pixels less than half opaque become V-Chat's transparent green.

**Languages.** Names, links and the about text may be in any language. The original V-Chat shows them if they are Western, or Cyrillic on a Russian Windows; OpenVChat shows them all.

**Scene settings:** background colour, height limits (when there are no limit objects), ambient light, the about text (a Blender text), a folder of sounds to copy, a palette to copy, the texture format (GIF, as V-Chat's own worlds use, or 8-bit PNG), and the largest texture side.

## Export

**File > Export > V-Chat world (folder)**, or the button in the scene's V-Chat world panel. Pick or make the world's folder. The export writes:

```
Data\world.wdb       the world
Data\hotlinks.txt    its web links and portals
Data\about.txt       its about text
Data\world.pal       its palette: the one you chose, or one made from the textures
Images\*.gif         its textures, 8-bit, with sides that are powers of two
Sounds\              the sounds you chose
```

Put the folder in V-Chat's `Worlds` folder. The export reports what it changed or left out in Blender's status bar and in the system console: resized textures, cameras left out, a portal that cannot be walked into.

Flat, convex polygons go out whole, as V-Chat's own worlds have them; others are split into triangles. Meshes too large for one V-Chat mesh are split. Textures keep their size when they came in with a V-Chat world and already suit the client; others are scaled to powers of two no larger than the largest side you chose. An animated texture is scaled frame by frame.

## For scripts and agents

`vchat_worlds.api` does all of this from Python, with plain values in and out: `import_world`, `export_world`, `describe_scene`, `set_world`, `set_object`, `describe_world` and `check_world`. [docs/agents.md](../docs/agents.md) has an example.

## Round trips

Importing a world and exporting it again gives the same world. The tests check this for all 53 shipped worlds: frame names and order, every frame's place, geometry, texture coordinates and facing per texture, lights, spins, walls, height limits and hotlinks. To keep worlds that exact, the importer stores a few details on objects, materials and lights as custom properties starting with `vchat_`. They do no harm in worlds you make yourself.

Some of what the importer does to fit V-Chat's worlds into Blender:

- A second face on the same corners, often the back of a two-sided wall, gets corners of its own, since Blender keeps only one.
- Some frames are sheared (their axes are not at right angles), which an object's location, rotation and scale cannot hold. The shear goes into the object's parent-inverse matrix, so the world still looks right.
- Hotlinks for objects a world does not have are kept and written back.

## Tests

With Blender's Python module (`pip install bpy`):

```
python -m unittest discover -s blender/tests
```

Set `OPENVCHAT_ORIGINALS` to a folder of your own V-Chat files to round-trip every world in it.

## Locating or importing your V-Chat 2.0 files

Open **Edit → Preferences → Add-ons → V-Chat worlds** in Blender to auto-detect an installed Microsoft V-Chat 2.0 folder, import a downloaded archive (`.zip`, `.exe`, `.cab`), or save a folder to the shared OpenVChat configuration (`openvchat.ini`). **File → Import → V-Chat world** opens directly in that configured worlds folder.
