# OpenVChat Studio

Use Studio to build a walkable room, check an existing world or make an avatar. The starter uses original generated art and sounds. You can work offline without a Microsoft V-Chat installation, an agent or Blender.

Open **OpenVChat-Studio.exe** in the Windows package, or **OpenVChat Studio** in the Start menu. **Try Moon Hall** opens the sample room directly in the client. Its editable plan is in `Demo/Worlds/Moon Hall/studio.json`.

In the Linux and Mac packages, start `openvchat-studio.sh`; from a source checkout, run `python tools/vchat_studio.pyw`. Both need Python 3.10 or later with Tk 8.6 (`sudo apt install python3-tk` on Debian and Ubuntu).

![Studio's 3D view of Moon Hall with the arch selected](images/openvchat-studio.png)

## Build a first room

1. **Floor plan** opens with Moon Hall. Choose a name, in any language, and materials. Midnight uses marble and stars, Courtyard uses stone and wood, and Gallery uses wood and stained glass.
2. Choose a column, block, spire or arch. Click an empty point to place the object. Select and drag any object to move it. **Snap to grid** aligns new objects and dragged objects to the two-unit grid. The yellow arrow marks the arrival point.
3. Choose **Build world** and select a parent folder. For a world you want the client to discover by name, select the `Worlds` folder in your V-Chat data directory. You can also use any writable folder for a standalone preview.
4. Studio generates and checks a new world directory. The **World inspector** opens the exported map. Choose **Open in 3D** to start the desktop OpenVChat client with this world. If Studio cannot locate the client, it asks you to select the executable. Preview uses `studio-preview.ini` beside your shared configuration and starts with no IRC server.

### Edit a layout

Choose a shape on the canvas or in **Selected object**. Enter an exact east (X), north (Z) or base height (Y) position. Turn is clockwise in degrees. Width and depth are measured before the turn. Columns and spires have equal width and depth. Use **Color** for an individual surface, or **Reset** for the theme color. Press Enter or **Apply changes**.

**Block movement** adds collision walls at floor level. Clear it for floating decorations that visitors should walk under. Studio keeps shapes within the 18 × 18 room, between heights 0 and 4.5, and clear of the yellow arrival arrow. It allows shapes to overlap. Use the object list to select a shape behind another.

Use **Duplicate** then drag the copy. Use **Eraser** or select an object and choose **Delete** to remove it. In **Plan** you can also right-click to erase. **Clear** empties the room. **Undo** and **Redo** cover up to 100 object changes, including Clear.

With the canvas focused, Ctrl+Z undoes an edit and Ctrl+Y redoes it. Arrows move the selected object by 0.1 units, or two units with snapping. R turns by 15 degrees, Delete or Backspace removes, and Escape deselects. With no selection, arrows move the cursor and Space or Enter places the current shape. Up moves north even after you orbit the camera.

Studio applies pending **Selected object** fields before a canvas move, turn, deselection, deletion or Clear. Invalid values stay in place for correction. If you enter X = 5.4 and press Right on the canvas with snapping off, the object moves to 5.5. Undo once to return to 5.4, then again to recover the earlier settings. A new field edit starts a new undo history branch and clears the previous Redo choices.

### Edit in 3D

In **Floor plan**, choose **3D view** above the canvas. **Plan** and **3D view** share your objects, selection and undo history. The compass points north. The yellow arrow shows where visitors arrive.

| Action | Control |
| --- | --- |
| Inspect a shape | Select it, zoom in, then right-drag to orbit and tilt. Its midpoint stays in the same place on screen. Other shapes can still pass in front. |
| Look around the room | Middle-drag to pan. Press **Escape** on the canvas to deselect, then right-drag to orbit the room. **Fit** brings the whole room back into view. |
| Get a closer look | Roll the wheel over the point of interest, or use **+** and **−**. **Fit** restores the starting view. |
| Add a shape | Choose a tool such as **Block** and click an empty spot on the floor. |
| Move freely | Choose **Select / move**, leave **Move** on **Free**, and drag a visible face along the floor. |
| Move along one axis | Choose **X east**, **Y up** or **Z north** below the canvas, then drag a face. The dotted guide follows the room axis as you orbit. |
| Change direction mid-drag | Tap **X**, **Y** or **Z**. Tap the same key again to return to free movement. |
| Cancel a drag | Press **Escape** before releasing the mouse. The original placement stays selected. |
| Raise or lower an object | Drag **Lift** vertically. |
| Stretch or shorten | Drag **Height** vertically to change the top while leaving the base in place. |
| Rotate | Drag **Turn** right for clockwise or left for counterclockwise. |
| Resize proportionally | Drag **Scale** right to enlarge or left to shrink. |

A direction lock lasts one move. Release the mouse to return to **Free**. While you are dragging, try switching axes without moving the mouse. Studio recomputes the preview from where you started. With **Snap to grid** on, an X or Z lock snaps just that coordinate to the two-unit grid. A Y lock raises or lowers the base smoothly between the floor and ceiling.

Each drag makes one edit when you release. If a change would put the shape outside the room or block the arrival point, Studio keeps the original and explains why in the status bar. For exact measurements, use **Selected object**. Clicking a visible surface picks the nearest shape, including through an arch opening. The object list also lets you select a hidden shape.

Studio draws an orthographic cutaway using the exported object geometry with simplified materials and shadows. Build the room and choose **Open in 3D** in the inspector to see the textures, walls and classic palette from a visitor's perspective. Camera adjustments stay in the editor.

V-Chat shows a room in 256 colors. Studio puts every object's own color into the room's palette, so Classic and the original program show it exactly, and gives the rest to the floor and the walls. Avatars use the same palette there.

### Save your work

**Save plan** writes a separate editable JSON file without building. **Open plan** reads these files, including original version 1 grid plans. New version 2 plans store individual positions, rotations, dimensions, colors and collision settings.

The world folder contains `Data/world.wdb`, `Data/world.pal`, `Data/about.txt`, tiled GIFs in `Images`, an editable `studio.json` and optional arrival and collision audio in `Sounds`. Keep the folder together. Use **Open plan** to reopen `studio.json`. Give the room a fresh name before rebuilding in the same parent folder. Studio protects existing worlds, plans and PNGs from replacement.

## Inspect an existing world

Choose **World inspector → Open world.wdb** and select a world's `Data/world.wdb`. Studio reads it alongside its palette, images and hotlinks. The checks include cameras, geometry, height limits, missing textures and portal references. The numbered map legend appears in the report. Use **Save map** to write a PNG.

These checks describe the files. Check the layout, movement and sound in the client before sharing a world. The inspector is read-only. For freeform mesh work and editing existing WDB files, use the OpenVChat Blender add-on.

## Make an avatar

Open **Avatar** to see the starter character. Choose colors and an accessory, then **Create character** to update the preview. The preview uses the same indexed colors and frame sequence as the exported avatar.

Click a thumbnail below the preview or choose its name from the frame list. On the strip, **Left** and **Right** step between poses, and **Home** and **End** jump to either end. A gold dot marks a pose with protected edits. Selecting a gesture pose such as Wave B also selects its animation. **Play** returns to your selected pose, so you can continue editing that frame.

To compare costumes on one pose, select **Wave B**, change the accessory and choose **Create character**. Studio keeps Wave B and the Wave gesture selected. **Undo** and **Redo** let you compare the two versions. Importing a new picture starts at the front pose.

### Try the avatar in your room

Choose **Try in Classic**. Studio builds a temporary copy of the current **Floor plan** and opens it in the local Classic client with the full twenty-frame strip. Apply any pending object or costume changes first. If Studio cannot find the client, choose your OpenVChat client executable when prompted.

Check the portrait and gesture controls against the room lighting and colors. The session uses separate preferences with automatic server connection disabled. You can keep editing in Studio. Close Classic and try again to see newer edits. The temporary copy is removed when the client exits normally. This preview does not save your project or export a permanent PNG.

### Edit the frames

While a color or accessory change is pending, the old artwork stays visible. Saving and editing frames pause until you apply the changes or choose **Revert**. Revert restores the controls to match your preview. **Create character** generates all twenty poses again. If you imported artwork or changed a pose, Studio asks before replacing it.

**Use a PNG or GIF** replaces the preview with a picture of your choice. A single picture fills all twenty frames. A 128 × 2560 strip supplies twenty 128 × 128 frames in V-Chat order. Transparency and pure green are invisible in V-Chat.

Choose a frame such as Wave A. **Save frame** exports a 128 × 128 transparent PNG for editing. Use **Replace frame** to bring the picture back, **Mirror** to flip it horizontally, or **Copy from** and **Replace selected frame** to reuse another pose. Single-frame import fits the picture to the frame, aligning its bottom edge. Studio preserves the other nineteen frames. When all 256 palette slots are occupied, new colors use the nearest available opaque shade. Preview the gesture to check the result.

**Undo** and **Redo** restore the artwork, colors and accessory together. Studio remembers up to twenty changes during an editing session.

### Paint one pose

1. Select **Wave B** in the frame list, then **Paint pose**. The checkerboard indicates transparency. **Actual size** shows the live 128 × 128 frame as you work.
2. Choose a swatch or click the hexadecimal color button to choose a different ink. With **Pencil**, drag to draw. **Brush size** sets the square tip from 1 to 15 pixels. Use **Erase** to reveal the scene behind the avatar.
3. Choose **Fill** and click inside a closed outline to color a connected region. It follows matching pixels up, down, left and right. If the fill leaks through a gap, press **Ctrl+Z**, close the gap with Pencil, then fill again.
4. Right-click a pixel to sample its color, or choose **Pick** and click. Sampling transparency switches to Erase. Scroll over a detail to zoom, turn on **Grid** to line up individual pixels and middle-drag to pan. The scrollbars and **+**, **−** and **Fit** buttons also work without a wheel.
5. **Undo** and **Redo** in this window remember up to 100 strokes. **Ctrl+Z** and **Ctrl+Y** also work. **Cancel** or **Escape** leaves the original pose untouched. **Apply pose** commits all strokes to the selected frame as one change. You can still undo the entire edit in the Avatar tab.
6. Select **Wave** and click **Play** to see the change appear twice in the animation. Save an editable project and a PNG as described below.

All twenty frames share 256 palette slots. The editor protects colors used by the other nineteen frames. If the palette has no free slot, it shows the nearest available opaque color in the ink swatch before you draw. Pure green is reserved for transparency.

### Change the costume and keep your drawing

After painting a starter pose, try changing **Cloak** or switching from **Orb** to **Lantern**. Choose **Keep edits**. Studio draws the new costume under your painted pixels, preserving their exact colors and any areas you erased. Play the gesture and check how the drawing sits against the new costume. The marks stay at their original coordinates. **Undo** restores the previous costume and drawing together.

- **Replace frame**, **Mirror** and **Replace selected frame** protect the entire destination pose, so that pose keeps its old costume. If you want to start fresh, **Reset** asks before rebuilding all twenty poses.
- Protected colors and transparency get priority in the shared palette. Studio approximates new costume colors when all 256 entries are in use. The Classic client also maps colors to its own scene palette.
- In older edited projects such as Vesper, Studio compares the artwork with the saved starter settings and keeps pixels whose colors differ. Check older mirrored or imported poses carefully. If no complete starter pose still matches, Studio leaves the artwork untouched. Choose **Revert** to resume editing. A character imported using **Use a PNG or GIF** has no starter costume to update.

### Keep an editable costume

1. Under **Avatar project**, choose **Save as** and give the project a fresh name such as `Maris.avatar.json`. The file holds the seven color settings, accessory, selected frame and gesture, palette and all twenty finished poses. It includes your frame edits and imported artwork, so you can move the project without the original pictures.
2. Choose **Avatar project → Open** to resume. Studio remembers which pixels to protect across future costume changes. Editing a project in an earlier version can discard this information.
3. For the client, use **Save preview as avatar PNG** and enter a new filename. For local use you can save it under `Shared/Avatars` in your data folder. This exports the finished strip without the editor settings. The **Unsaved project** reminder stays visible until you save an editable copy. If you try to close, open another project or import a picture with unsaved changes, choose **No** to return and save. Studio never publishes your files.

## Stage a scene with a floating block

Try this exercise with the six starter objects in Moon Hall. Use a fresh data folder with `Worlds` and `Shared/Avatars` subfolders to keep the results separate from existing rooms.

1. Name the room **Tidal Garden**, select **Gallery** and keep sounds enabled. Add a **Block** near the center. Try dragging it, undoing the move and redoing it.
2. Set X to `-0.54`, Z to `-3.2`, Y to `1.95` and Turn to `38`. Set width, height and depth to `0.65` each. Clear **Block movement** and pick a mint green color (RGB 71, 239, 182). Choose **Apply changes**.
3. **Build world** in the new `Worlds` folder. Choose **Open in 3D**. From the entry the block should appear left of center near the top of the arch's pillars. Back in Studio, reopen `Worlds/Tidal Garden/studio.json` and select the block to check its settings.
4. In **Avatar**, choose **Orb**. For the Sorrel costume, use burgundy for Cloak (`#792d44`), dark red for Hair (`#481827`), gold for Trim (`#fdad5c`) and mint for Glow (`#78edba`). Leave the other colors at their defaults. Choose **Create character**, play **Wave** and save as `Shared/Avatars/Sorrel.png`.
5. Choose **Avatar project → Save as** and save `Sorrel.avatar.json`. Reopen the project and play **Wave** again. Choose **Use a PNG or GIF** to check the exported strip separately.

## Checks for maintainers

Run `python tools/vchat_studio.pyw --smoke-test` or pass `--smoke-test` to the Windows Studio executable to construct the UI, verify all six starter objects render in 3D, paint a stroke, keep it through a costume change, undo and redo, and reopen a temporary avatar project. The test uses a working graphical session and closes without displaying a window.

Run `python python/tests/test_studio.py -v` for round-trip, validation, error handling and UI tests. Run `python python/tests/test_studio_view.py -v` for camera and picking checks, comparison against exported WDB vertices, and the drag, undo, save and reopen workflow. The Tk tests skip when a display is unavailable.

Run `python python/tests/test_studio_avatar.py -v` for pose selection, playback, temporary Classic previews and cleanup. These checks replace the client launch with a test double.
