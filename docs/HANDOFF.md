# Standalone Voxel Character Studio (v0.5.0) — Agent Implementation Handoff

## Mission
Build the **Standalone Voxel Character Studio** as an independent Windows 11 C++20 workstation application that also plugs cleanly into the `world-of-legend` game engine.

## Critical Scope Boundary: Authoring Tool vs. Game Feature
- **This Standalone Studio** focuses **strictly** on in-depth, head-to-toe micro-voxel character design: sculpting, voxel layers, PBR/emissive/translucent materials, color palettes, modular part & socket authoring, look-dev lighting/animation testing, rig validation, LOD generation, and preset/asset export.
- **Zero Game Logic** belongs in this app. Heritage selection (the 20 parent bubbles), hybrid genetics blending, stats, passives, professions, and world spawns are **In-Game Character Creator** features that consume the presets and modular kits authored here. (In-game mockups are included in `references/ingame_creator_screens/` solely to show how exported assets will be consumed.)

## Locked Technical Stack & Contracts
1. **Language & Build:** C++20, CMake + MSVC on Windows 11 (targeting NVIDIA RTX 5000 series GPU).
2. **Graphics (`StudioViewport`):** **OpenGL 4.6 Core Profile + GLSL** via GLFW + GLAD. Use Direct State Access (DSA) and Compute Shaders + SSBOs for sparse voxel brickmap rendering/meshing. **Cross-project note:** `world-of-legend` renders with **D3D11 + HLSL** (`src/renderer.hpp`, `region/shaders/*.hlsl`), so `StudioCore` must stay renderer-agnostic and `.wolchar` must remain GPU-API-neutral for M4 integration.
3. **UI (`StudioUI`):** **RmlUi** (`.rml` / `.rcss` with OpenGL + GLFW backend) bound to `StudioCore` via `Rml::DataModelConstructor` reactive data models.
4. **3-Layer Pluggable Architecture:**
   - `StudioCore`: Pure C++20 static library. **Strictly forbidden** from including OpenGL, GLFW, or RmlUi headers. Owns voxel brickmaps, Command Pattern undo/redo, 24-joint rig validator, LOD 0–3 downsampler, `.vox` importer, procedural placeholder generator, and `.json` / `.wolchar` serialization.
   - `StudioViewport`: Swappable rendering interface (`IStudioViewport`) implemented in OpenGL 4.6 for standalone mode and replaceable by the game engine's renderer when embedded.
   - `StudioUI` + `StandaloneHost`: Thin RmlUi frontend + window loop.
5. **Coordinate System:** **OpenGL Default** — Right-Handed, `+Y` Up, `+X` Right, `-Z` Forward (camera looks down `-Z`; character faces `+Z` toward the studio camera). Origin `(0, 0, 0)` is center-bottom on the pedestal floor.
6. **Canonical Scale, Storage & LOD Chain:**
   - **LOD 0 Voxel Size:** `2.5 cm` (`0.025 m`).
   - **Standard Human Height:** `70 voxels = 1.75 m` (note: early UI mockups printed `48–52 voxels`, which is superseded by this canonical `70-voxel` spec).
   - **Pre-M4 Scale Reconciliation Required:** `world-of-legend/AGENTS.md` currently lists `~5.7 mm` hero rig / `20–25 mm` props / `0.05 m` buildings / `0.10 m` terrain, whereas this studio defines **LOD 0 = `2.5 cm` (`0.025 m`), `70 voxels = 1.75 m`**. Reconcile the target character voxel scale explicitly before M4—do not silently convert or overwrite either spec.
   - **Storage:** Hollow surface shell (hard cap: `20,000` shell voxels at LOD 0).
   - **LOD Chain:**
     - `LOD 0`: `2.5 cm` (~15k–20k shell voxels) — Studio & close-up hero.
     - `LOD 1`: `5.0 cm` (~3.5k–5k voxels) — Standard gameplay.
     - `LOD 2`: `10.0 cm` (~800–1,200 voxels) — Mid-distance NPCs / crowds.
     - `LOD 3`: `20.0 cm` (~150–250 voxels) — Far silhouettes.
7. **Starting Base Assets (Both Options Required):**
   - **Default Plain Placeholder:** On launch (or `File -> New`), generate a clean, neutral 70-voxel-tall procedural humanoid mannequin mapped to the 24-joint rig (zero external dependencies).
   - **Premade Model Import:** Support importing external `.vox` (MagicaVoxel RIFF) files as well as existing `.json` studio projects / `.wolchar` packages, with automatic Z-up to OpenGL Y-up conversion, origin grounding, and 2.5 cm scale normalization.

## 4 Verifiable Milestones
- **M1 — Workstation Shell, Viewport & Base Assets:** Window opens on Windows 11 with Starry Space skybox, orbit/zoom camera, height ruler (`1.75m / 70v`), renders the default procedural 70-voxel placeholder on the pedestal, supports `.vox` import, and round-trips `.json` project save/load.
- **M2 — Modular Assembly, Sockets & Material Studio:** Slot-based head-to-toe modular assembly (`Head`, `Hair`, `Chest`, `Arms`, `Legs`, `Back/Appendages`, `Offhand`, `Main Hand`), named socket snapping, full per-voxel PBR/emissive/translucency material editor, and 5 viewport lighting presets (`Starry Space`, `Daylight`, `Dungeon`, `Underwater`, `Biolume`).
- **M3 — Direct Voxel Sculpting, Layers & Rig Validation:** 3D voxel brush (`Add`, `Subtract`, `Paint`, `Smooth/Erode`, `Extrude`, `Eyedropper`, `Erase`), brush sizes (`1^3`, `2^3`, `3^3`), shapes (`Cube`, `Sphere`, `Cylinder`), X-symmetry, 2.5 cm grid snap, wireframe bounding box, non-destructive `Voxel Layer Stack`, uniform Command Pattern Undo/Redo, and live 24-joint `RigIntegrityReport` (joint-bridge + orphan-voxel checks).
- **M4 — LOD 0–3 Pipeline & Engine Export:** Live LOD 0–3 preview toggle (`2.5cm -> 5cm -> 10cm -> 20cm`), binary `.wolchar` runtime export + `.json` preset export, and verified load inside `world-of-legend`.

## Explicit Non-Goals (Do NOT Build in v0.5)
- No in-game heritage selection, hybrid genetics math, stats, passives, professions, or world spawn logic inside the standalone app.
- No real-time cloth/hair physics simulation or custom audio synthesizer.
- No networking, cloud sync, or multi-user editing.

## Package Contents
- `docs/ARCHITECTURE_AND_UX_SPEC.md` — Full technical, OpenGL 4.6, RmlUi, rigging, `.vox` import, and `.wolchar` binary format specification.
- `include/voxel_character_studio.hpp` — C++20 `StudioCore` header (zero UI/GL dependencies).
- `include/studio_viewport_interface.hpp` — Swappable `IStudioViewport` C++20 interface.
- `data/studio_project.schema.json` — JSON Schema (draft 2020-12) for editable studio projects & character presets.
- `data/materials_palette.json` — 24 per-voxel PBR/emissive/translucent material definitions.
- `data/sockets_and_rig.json` — 24-joint humanoid rig definition and named modular attachment sockets.
- `data/races_and_parents_ingame_ref.json` — Reference catalog of the 10 races & 20 parent presets to be authored with this studio.
- `MANIFEST.json` — Complete index of all files and 23 visual references.
