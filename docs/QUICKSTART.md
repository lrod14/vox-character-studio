# Run the M2 Assembly workstation

Double-click [Studio-Assembly.cmd](../Studio-Assembly.cmd) in the M2 worktree. The window title should say **M2 Assembly**. Each checkout runs its own build. The launcher uses the local `studio.cmd` and rebuilds when the executable is missing, source files are newer, or the packaged UI or shaders differ. After code changes, close the studio and run `build.cmd` to rebuild and run the focused core checks.

Select **Assembly → Equip set** to dress a new mannequin. To restore a saved outfit, open its JSON project with Ctrl+O.

### Materials and lighting

Open **Materials** and use the arrows or **Shift + left click** on the model to select a shared material. The sliders change all voxels that use that material. **Ctrl + left click** creates a separate palette entry for a single voxel. The project has a finite palette. Replacing a modular part regenerates its voxels, including any isolated cells on that part.

Adjust RGB, roughness, metallic, emission, translucency and color jitter. Emission goes up to 400%. Translucency uses multisample coverage and keeps opaque shadows. **Revert material** restores values from when you selected that entry. Save the JSON project to keep your edits.

Choose **Starry Space**, **Daylight**, **Dungeon**, **Underwater** or **Biolume** in the Viewport panel. Lighting is a preview setting for the session and does not change saved material values.

The first build needs internet access, Visual Studio with Desktop development with C++, CMake 3.24 or newer, and Python 3 for the GLAD generator. The build can use Visual Studio's CMake and Blender's Python. Neither Python nor Blender runs with the application. The executable uses Windows 11 fonts and OpenGL 4.6 Core. Keep the `ui` and `shaders` directories beside it.

| Action | Control |
| --- | --- |
| Orbit, zoom, move vertically | Left drag, wheel, right drag |
| Frame body, torso, face | 1, 2, 3 |
| Reset camera, toggle rotation | R, Space |
| New mannequin, open JSON, import VOX, save JSON | Ctrl+N, Ctrl+O, Ctrl+I, Ctrl+S |
| Capture the viewport and panels | F12 saves a PNG in the working directory's `output` folder |

Drag a project or model into the window to open it. A MagicaVoxel scene loads its first pose, converts Z-up to Y-up, centers the footprint and grounds the model. Choose **Keep original voxels** for 1:1 import or **Normalize to 70 voxels** to fit the standard 1.75 m height. The supplied JSON schema allows saved heights of 32–96 voxels. You can preview other heights at 1:1, then import again with normalization to save. The shell limit is 20,000 voxels. The reader limits inputs to 64 MiB and two million expanded cells.

**Save project** writes a self-contained 0.5.0 JSON document. M1 stores the material table and sockets inline. Each layer carries its own bricks with cells in `[local_index, material, jitter, bone, flags]` order. Local indices use `x + 8*y + 64*z`. The original VOX file is optional after saving. External layer blobs and runtime packages are outside M1.

For a renderer-free build, configure CMake with `-DSTUDIO_STANDALONE=OFF` and build the `StudioCore` target. The standalone executable also accepts a file path and `--capture path.png` for a single hidden-window capture. In capture mode a VOX file uses original scale.
