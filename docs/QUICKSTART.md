# Voxel Character Studio quickstart

**Move the key light** by holding Shift and dragging the right mouse button over the viewport. Drag horizontally to orbit the light and vertically to raise or lower it. Shadows follow the light. Press **Shift+R** or choose an environment to restore its default lighting. This preview adjustment does not change your saved model.

Run [studio.cmd](../studio.cmd) for a new Hero. Run [Studio-Equipment.cmd](../Studio-Equipment.cmd) to start with all eight fitted slots filled. Each checkout uses its own build. The launcher rebuilds when the executable is missing or its sources, shaders or UI have changed.

## Create a reusable Hero base

Choose **New Hero** (Ctrl + N) from the editable Hero or Classic workspace. Start with **Mannequin**, **Slender** or **Broad**. Adjust chest, waist and hip width and depth together at each landmark in five percentage point steps. **Front**, **Side** and **Turn** change the preview. Each body stands 317 cells tall at 5.678 mm per cell. Hands, feet and rig pivots stay in place.

Name the body and choose **Save base** to write a small version 1 JSON recipe. **Load base** here restores its name and proportions for further adjustments. **Cancel** or Esc returns to the previous workspace with its history. A recipe already saved to disk remains available. **Create Hero** starts an unequipped project and asks before replacing unsaved Hero work. Classic stays parked. Use project **Save** and **Open** for sculpt, paint and equipment.

Check old armor in the equipment library. A size change can leave gaps or cause clipping. The same mannequin breastplate with clearance 2 and width 0 had zero clipped cells on Slender and 2,072 on Broad. Broad blocked equip. A fresh fitted shell on Broad had zero clips. Save hand edits separately before rebuilding. These checks cover the rest pose only.

Hidden running OpenGL captures of [Slender](base-slender.png), [Broad](base-broad.png), [the original plate on Slender](base-fit-slender.png) and [the same plate on Broad](base-fit-broad.png).

## Inspect fit

Run [Studio-Fit.cmd](../Studio-Fit.cmd) to edit the chest in a full outfit. Teal gear and the blue Hero are guides. Brushes target only the draft. Hidden pieces and the slot being replaced are excluded.

**Shared gear** counts each pink coordinate once, even when multiple slots share it. The slot list counts each intersection separately. Pink overlaps are allowed. Red body clipping takes priority on screen and blocks equipping. Choose **Inspect conflicts only** to see buried intersections, then **Show full draft** to resume the full view.

## Inspect a draft or worn outfit

Open **Rig** on the right. **Bones** colors the rigid bindings. **Bounds** boxes the visible cells of each binding at the displayed LOD. Gold boxes mark rest joints and cyan boxes mark sockets. Joint heights follow the standard rig. Lateral and depth positions follow the mannequin centerlines. Craft shows the draft sockets. Turn off **Bones** to see materials and bloom.

**Bridge cells** counts cells touching across a flex plane. Extend a shoulder guard past the elbow to check it. **Detached cells** counts loose cells. Try cutting through the stem of a projection. **Locate** focuses the first warning of each type at LOD 0 and exits conflict filtering. Checks use visible LOD 0 geometry even while previewing reduced detail. Craft checks the draft alone. On Hero, each worn piece is checked independently so another piece cannot hold a loose cell in place.

These rest-pose warnings are advisory. Each rigid binding uses its largest face-connected panel as the mount, with ties resolved by proximity to its rest joint. Separate shoulders and shins are intentional. A stepped ankle lip and a held weapon extending above the wrist are allowed. The checks do not simulate motion.

In Craft choose **View** for five lighting setups, bloom, edges and **LOD 0-3** (F1-F4). Rig, Craft View and reduced LODs are read-only. Return to **Fit** in Craft or **Viewport** and F1 on the Hero to edit.

## Make a reusable armor piece

1. Select **Equipment**, choose a slot and select **New fitted draft**. To change a worn piece, use **Edit**.
2. Check **Front**, **Side** and **Back** with **Ghost Hero + gear** on. Adjust **Clearance** and **Width** before detailing. **Clearance**, **Width**, **Fitted shell** and **Blank seed** ask before replacing sculpt and paint and resetting XYZ placement. This affects both sides even with a side selected. Choose **No** to keep the draft or use Undo after confirming.
3. Sculpt and paint at LOD 0. Hold **Alt** while dragging to orbit without drawing. Switch off **Ghost Hero + gear** to inspect the piece alone. For paired gear choose a side to edit independently.
4. **Info → Rename** sets the piece name (up to 64 UTF-8 bytes). Press Enter to apply or Escape to cancel. **Save piece** writes reusable JSON. Save under Documents/Voxel Character Studio/Equipment to appear in the library. Choose **Return without equipping** to leave the outfit unchanged.
5. To wear the draft, resolve red body clipping and check the projected outfit count. Select **Equip on Hero** or **Replace on Hero**, then **Save project**. Reopen the outfit, choose the slot and select **Edit**. Erase paint to reveal the sculpt material. XYZ or independent side placement uses JSON 0.8.9, which older builds cannot open. Without these offsets, layered outfits and outfits wearing custom-named pieces use 0.8.7. Simple outfits use 0.8.3. A standalone piece with only a name change can still use 0.8.0. Older composed outfits open with the visible finish as sculpt and an empty paint layer. Save a separate piece for reuse across Heroes.

### Find and preview a saved piece

In Hero **Equipment**, open **Equipment library**. The arrows cycle through all slots and individual slots. Enter an asset name or filename and press Enter or **Search**. **Clear** resets both filters. Compare the visible geometry, colors, filenames and counts on the cards. Use **Prev** and **Next** for additional pages. **Refresh** rescans the folder. **Browse JSON** previews a piece from another folder.

Select a card to see the piece against the current Hero with its actual saved placement. **Open in Craft** loads the previewed draft. **Cancel preview** returns to browsing. **Close** leaves the Hero unchanged. The library reads the top level of the folder synchronously, so large collections may take time to open.

### Import a weapon at Hero scale

1. Choose **Main hand** in Assembly, then **Equipment library → Import VOX**. The Assembly slot sets the import target. The library filter only changes the list.
2. Studio converts the first visible pose from Z-up to Y-up (X, Z, −Y). Every source cell occupies one 5.678 mm Hero cell. Check the occupied width, height and depth in millimeters. The main hand grips an upright weapon one eighth of the way up from its base. Other slots center the model at the rest socket. Paired shoulders center across X = 0.
3. Check the cyan **socket_hand_main** marker, inspect Front, Side and Rear, rotate in 90° steps around Y and adjust Z in five-cell steps. **Confirm import** starts an unsaved Craft draft. Fine-tune XYZ in Fit. Red body clips block equip. Closing the preview discards the import.
4. Save the piece or equip it and save the outfit. Keep the model within the slot bounds, 32 used colors and the remaining shared equipment and palette limits. **Ctrl+I** and VOX drag/drop retain the Classic import workflow.

[Hidden running OpenGL capture of two helmets](library.png) and [native weapon preview](library-weapon.png).

### Adjust placement without rebuilding

In **Fit**, use the **Socket** controls to move one native cell (5.678 mm) per click. Positive X goes screen-right in Front view, positive Y goes up and positive Z goes toward the front camera. Each axis allows ±20 cells from the starting placement. For arms and legs, choose **Left**, **Right** or **Both** under Sculpt. Different offsets appear in L / R order. Both moves the two sides in the same direction. **Reset** removes the selected side’s offsets, or both in Both mode. Undo and Redo include placement. A move or reset stops if any layer, cut or selection would leave its slot or cross a paired centerline.

Placement moves the edited geometry, including hidden layers and paint. The socket anchors stay fixed. Piece and outfit JSON retain native offsets. Older depth-only saves start with shared Z and zero X and Y.

Red marks occupied body cells and sealed air pockets at rest. Air connected to the outside through cell faces is free, including passages between limbs. A single face-sized hole can open a hollow shell. Diagonal contact alone cannot. Hidden layers and sculpt cuts affect fit. Pink marks overlap with visible neighboring gear and allows equip. Poses are unchecked.

The Hero body has a 125,000-cell limit. All worn items together share another 300,000 cells. Replacing a piece subtracts the previous piece from the projected count. A piece has up to 32 material IDs. The whole project shares 255, including unused palette entries.

## Sculpt on layers and extract headwear

1. Open **Layers** on the right in Hero or Craft. **New** inserts a sculpt above the active one. Type **Horns**, then press Enter or **Rename**. Click a sculpt name to activate it. The **>** marks the brush target even when inspecting another row. The eye hides it and the lock protects it.
2. Build horns with Add and X symmetry. **Duplicate** copies the geometry and cuts. **Move up** increases priority within the sculpt stack. Undo a move with Ctrl+Z. **Clear** empties a layer. **Delete** asks first and keeps at least one sculpt layer and one draft cell. Layer names accept 32 characters. A stack holds up to 64 sculpt layers. Hidden and overlapping source cells count toward storage.
3. **Select layer** replaces the coordinate mask with the visible row's occupied coordinates, excluding cuts above it. In **Sculpt** at LOD 0, **Shift + click** toggles a cell. Visible selected cells turn cyan. A nonempty mask restricts brush destinations, fill and unique voxel edits. **Deselect** restores unrestricted editing. Clear the mask before growing beyond its boundary. Layer operations and shared material changes affect the entire layer or swatch.
4. On the Hero, select the visible horns, choose **socket_head** with the arrows and press **Extract piece JSON**. This copies visible body and sculpt cells at the selected coordinates, with separate visible paint and up to 32 local materials. The chosen slot determines rigid binding and bounds. Worn gear is excluded. Hide the source horns and open the file in **Equipment library** to check fit before equipping.
5. **Save project** or **Save piece** retains order, active layer, masks and hidden geometry. Paint is a shared coordinate overlay across sculpt layers. Use **Edit** in Equipment to change layered gear. Refit replaces the full stack and mask. Source data can increase save size. Studio rejects writes above 64 MiB before replacing a good save.

[Hidden OpenGL capture of the selected horns](layers.png) and [extracted piece in Craft](layers-piece.png).

## Draw a stroke

In **Sculpt** at LOD 0, click for one stamp or hold the left button to see the wire preview. **Freehand** follows the pointer. **Line** redraws from the press point to the current endpoint. Release to apply one undoable edit. Escape or losing focus cancels an unfinished stroke. Start again after crossing empty space or a jump in depth.

Choose a width of **1, 2, 3, 5 or 7** native cells. Add and Subtract use volume, while Extrude and Smooth work one step at a time. Paint and Erase paint affect the contact surface. Overlapping stamps use the original surface, so retracing a stroke cannot dig deeper.

With **Paint** or **Erase paint**, select **Fill** and click a face. Fill follows four connected neighbors on the same exposed plane with matching visible material. A region over 4,096 source cells is rejected in full. X symmetry also targets the reflected cells. Switch it off to edit only the clicked side.

## Choose a grid and save format

| Workflow | Hero | Classic |
| --- | --- | --- |
| Standard mannequin | 317 cells at 5.678 mm, about 1.80 m | 70 cells at 25 mm, 1.75 m |
| Editable work | Hero project or equipment JSON | Classic project JSON |
| Runtime | **Export pair** writes JSON and read-only WOLC v2 | **Export pair** writes JSON and WOLC v1 to a fresh file stem |
| MagicaVoxel import | Switch to Classic first | Keep original voxels or normalize to 70 |

Switch grids with **Classic** or **Hero Grid**. Save each project before closing Studio. Switching grids does not convert a project. Reopening a Classic runtime package gives a composed base. Open its JSON for editable layers. See [WOLC formats](WOLC.md).

### Deliver and inspect a Hero

Leave Craft, choose **Viewport** and press **F1**. Resolve rig warnings,
then use **Export pair** (Ctrl+E). Choose a new name on a local drive with
hard links. Both filenames must be unused. Open the .wolchar and use **F1–F4**
to inspect each level. Use **Open** on the matching .json to resume editing
layers, worn pieces and paint.

On an assembled Hero, choose **Rig → Neutral**, **Walk** or **Combat**.
Toggle **Bones**, **Gold joints** and **Cyan sockets** and orbit with Alt+drag
to inspect elbow and knee seams and gear placement. These static stances
ground the supporting foot. Each cell follows one bone. Stepped caps fill
joint interiors for display. Bounds and cell locations use Neutral. Returning
to Viewport restores the authored rest pose. Rig warnings describe the original
LOD 0 layers.

**Gear vs body** checks visible equipment at native LOD 0 in the background,
even while viewing a coarser level. **Blocked at rest** counts gear cells on
the body or inside sealed spaces. **New shell clips** counts other gear cells
that overlap the posed body shell, once per cell. Face contact is allowed.
The check is advisory and never changes equip, save or export decisions.
It excludes preview caps, gear against gear, motion between stances and gear
that moves entirely behind the shell without touching it. A zero count still
needs visual inspection. **Check incomplete** means the check failed or hit
its eight-million candidate limit. WOLC checks use only the composed cells.

Hidden running build captures show [Slender in Neutral](pose-fit-neutral-slender.png)
with zero clips and [Broad in Combat](pose-fit-combat-broad.png) with 428 new clips.

Hidden running OpenGL captures show Slender in [Neutral](pose-neutral-slender.png)
and [Walk](pose-walk-slender.png), then [Walk after WOLC reload at LOD 3](pose-walk-runtime-coarse-slender.png).
Compare Broad in Combat with [rig markers](pose-combat-markers-broad.png)
and [the reloaded shell](pose-combat-runtime-broad.png).

Classic VOX import uses the first pose, converts Z-up to Y-up, centers the footprint and grounds the model. Classic saves require a height of 32–96 voxels and at most 20,000 shell cells. For an imported model outside the height range, reimport with normalization before saving.

## Controls

| Action | Control |
| --- | --- |
| Sculpt, orbit while sculpting, zoom, pan across the view | Left click or drag, Alt + left drag, wheel, right drag |
| Focus a visible cell at LOD 0 | Hover the cell and press F |
| Toggle perspective / orthographic | O or the projection button |
| Orthographic front, side, top, back around the current focus | 4, 5, 6, 7 |
| Show or hide Craft bounds, frame the entire editable volume | V, B |
| Frame body, torso or face in character view | 1, 2, 3 |
| Reset camera, toggle character rotation | R, Space |
| Undo, redo | Ctrl+Z, Ctrl+Y |
| Preview character LOD 0–3 | F1–F4. Return to F1 to edit |
| New Hero, open, save | Ctrl+N, Ctrl+O, Ctrl+S |
| Import Classic VOX, export character pair | Ctrl+I, Ctrl+E |
| Capture viewport and panels | F12 writes a PNG under output |

To work on a weapon tip, hover the tip and press **F**. Use **4** for a straight front view, then right-drag in either direction and scroll to zoom. **O** preserves the framing at the focus plane. **R** resets perspective. Ghost guides never receive focus.

In Craft, **B** shows the blue box for the active slot or selected side. The box can extend off screen at close zoom. Toggle it independently of the ghost with **V**. Hover before drawing. Mint marks accepted additions and paint, orange marks removal, and red outlines flag rejected cells. The message above the controls suggests a correction. A stamp crossing a slot boundary applies only its valid cells. Exceeding the cell budget blocks the entire stroke. Fill previews the matching region. A red seed warns when the fill would exceed 4,096 cells.

### Named materials

Open **Materials → Swatches** on a Hero, Classic project or equipment draft. Click a color by name. The top arrows step through the palette, and **Previous 6** and **Next 6** move between pages. **New** creates a neutral finish. **Duplicate** copies the selected finish. Type a name and press Enter or click **Rename**. Under **Finish**, drag a slider and release to commit one undo step.

To add a fifth accent, start a fitted chest, browse the lower preset arrows to **Floating Violet**, click **Import preset**, then rename it. In **Sculpt → Paint**, draw on the shell. Save the piece or equip it and save the Hero. Reopen with **Edit equipped** to change the local finish. Import copies one of 24 bundled finishes. Changes to a draft stay local until equip.

A piece holds 32 materials. The project shares 255 IDs across the body and worn gear. Each equipped piece needs space for its entire palette, including unused colors. The free count excludes reserved IDs (four fit colors, three Hero base colors or eleven Classic slots). A failed equip leaves the current outfit intact. **Clean** removes unused custom swatches in the active palette. Built-in finishes, sample colors, hidden layers, sculpt beneath paint and worn palettes retain their colors. Existing project names are preserved on load. New names use up to 32 characters in the editor. Clean a piece in its draft, then equip again to release unused project IDs. Ctrl+Z undoes cleanup.

In character **Materials**, Shift + left click selects a shared material. Ctrl + left click isolates a voxel using a palette entry. In the equipment editor, use the piece palette. Material controls include color, roughness, metallic, emission, translucency and jitter. Lighting presets affect the preview only.

## Build on Windows

The first build needs internet access, Visual Studio with Desktop development with C++, CMake 3.24 or newer and Python 3 for GLAD. The build can use Visual Studio's CMake and Blender's Python. The app uses Windows fonts and OpenGL 4.6 Core. Keep the ui, shaders and data folders beside the executable so bundled materials remain available.

With Studio closed, [build.cmd](../build.cmd) builds Release and runs the core checks. For a renderer-free build, configure CMake with `-DSTUDIO_STANDALONE=OFF` and build StudioCore. The executable accepts a file path and `--capture path.png` for a hidden-window capture. Capture mode imports VOX at original scale.
