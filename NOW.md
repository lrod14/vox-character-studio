# NOW · M1 Workstation shell, viewport and base assets

- **Goal:** Open the standalone Windows studio on a neutral, articulated voxel mannequin.
- **Try it:** Run `studio.cmd` at the project root. See [controls and build notes](docs/QUICKSTART.md).
- **Done when:** Launch shows a grounded 70-voxel / 1.75 m body, pedestal and ruler in Starry Space at 60 FPS or better. Orbit and zoom work.
- **Done when:** Importing a MagicaVoxel scene preserves orientation and grounds its feet. Both original scale and 70-voxel normalization work.
- **Done when:** Saving and reopening a project restores its voxel data and materials.
- **Skip for now:** Modular authoring, sculpt tools, rig audit, LOD generation and engine packages belong to M2–M4. Freeze after user review.
- **Branch / PR:** `feat/m1-workstation` · baseline `23247e5` pushed to `origin/main`, no PR open yet.
- **Status:** Release launched on RTX 5070. Core checks passed. Reported `65–66 FPS` (~15.2–15.4 ms/frame) has not yet been labeled vsync/display-capped vs. uncapped stress measurement—confirm capture mode during visual review before freeze.
