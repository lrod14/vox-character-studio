# Standalone Voxel Character Studio — Architecture & Technical Specification (v0.5.0)

## 1. Pluggable 3-Layer Architecture

```text
+-------------------------------------------------------------------+
| StandaloneHost (GLFW window + input)  OR  world-of-legend Engine  |
+-------------------------------------------------------------------+
| StudioUI (RmlUi .rml/.rcss + DataModels)  [Swappable per context] |
+-------------------------------------------------------------------+
| StudioViewport (IStudioViewport -> OpenGL 4.6 Core DSA + Compute) |
+-------------------------------------------------------------------+
| StudioCore (Pure C++20 Static Lib: Brickmaps, Rig, LOD, Commands) |
+-------------------------------------------------------------------+
```

### Strict Dependency Rules
1. `StudioCore` **must never** `#include` `<GL/...>`, `<glad/...>`, `<GLFW/...>`, or `<RmlUi/...>`.
2. Every mutation to character state (slider change, socket swap, material edit, voxel brush stroke) **must** execute through `ICommand` in `StudioCore::CommandHistory` so Undo/Redo is uniform and UI-agnostic.
3. `StudioUI` communicates exclusively via RmlUi Data Models (`Rml::DataModelConstructor`) and command dispatchers. No voxel math or OpenGL calls in UI code.

---

## 2. Coordinate System, Scale & Voxel Storage

- **Coordinate System (OpenGL Default):**
  - **Right-Handed**: `+X` Right, `+Y` Up, `+Z` Out of screen (toward default studio camera), `-Z` Forward into screen.
  - **Character Orientation:** Character stands at origin `(0, 0, 0)` (feet resting on `Y = 0` pedestal plane), facing `+Z`.
  - **Symmetry Plane:** `X = 0` (X-axis mirroring maps voxel `(x, y, z)` to `(-x - 1, y, z)` in integer grid coordinates centered on `0`).
- **Canonical Scale:**
  - **LOD 0 Voxel Size:** `2.5 cm` (`0.025 m`).
  - **Standard Human Height:** `70 voxels` (`70 * 2.5 cm = 1.75 m`).
  - **Typical Race Height Range:** `56 voxels` (Dwarf, `1.40 m`) to `80 voxels` (Tall Tree/Orc, `2.00 m`).
- **Hollow Shell Storage & Budget:**
  - Characters are stored as **hollow surface shells** (1–2 voxels thick) inside **Sparse 8x8x8 Voxel Brickmaps** grouped by skeletal bone zone.
  - **Hard LOD 0 Budget Cap:** `20,000` occupied shell voxels.
  - Interior voxels are culled on export unless flagged as `translucent` or `emissive_core` (e.g., Spectral cores).
- **Per-Voxel Payload (Packed 32-bit or 16-bit per occupied voxel):**
  - `uint8_t material_id` (index into 256-entry Material LUT).
  - `uint8_t color_jitter` (subtle procedural luminance/hue offset so flat surfaces read organically).
  - `uint8_t bone_id` (0–23 primary rig joint, plus optional appendage bones).
  - `uint8_t flags` (bit 0: emissive override, bit 1: locked/protected layer, bit 2: floating allowed).

---

## 3. Starting Base Assets (Dual Path)

### Path A: Default Procedural Placeholder Character
- Generated purely in `StudioCore` with zero external file dependencies.
- Builds a clean, neutral grey/matte-clay **70-voxel-tall** humanoid mannequin pre-segmented across all 24 rig joints with default sockets placed.
- Used automatically on startup (`File -> New -> Default Placeholder`) so artists or agents can begin sculpting, painting, or snapping modular parts immediately.

### Path B: Premade Model Import
- **MagicaVoxel (`.vox`) Importer:**
  - Parses standard RIFF `.vox` chunks (`SIZE`, `XYZI`, `RGBA`, `MATL`, `nTRN`, `nGRP`, `nSHP`).
  - **Axis Conversion:** Converts MagicaVoxel's Right-Handed Z-Up `(x_mv, y_mv, z_mv)` to OpenGL Right-Handed Y-Up:
    - `x_gl = x_mv`
    - `y_gl = z_mv`
    - `z_gl = -y_mv`
  - **Normalization:** Centers X/Z around `0`, grounds minimum Y to `0`, and provides an import scale option (`Keep 1:1 Voxels` or `Normalize Height to 70 Voxels`).
  - Maps imported palette indices to closest entries in `materials_palette.json` or creates custom project material entries.
- **Studio Project / Engine Import:** Reloads `.json` studio projects (with layer stack) or `.wolchar` binary packages for re-editing.

---

## 4. OpenGL 4.6 Core + RmlUi Pipeline (`StudioViewport` & `StudioUI`)

- **OpenGL 4.6 Core Profile (GLFW + GLAD):**
  - Use **Direct State Access (DSA)** (`glCreateBuffers`, `glNamedBufferStorage`, `glCreateTextures`).
  - **Pass 1 (Background):** Fullscreen starry open space skybox (or selected biome IBL/backdrop: `Daylight`, `Dungeon`, `Underwater`, `Biolume`).
  - **Pass 2 (3D Scene):** Render circular voxel pedestal + character brickmaps (either via greedy-meshed per-bone vertex buffers updated on compute shader, or compute-shader DDA raymarching into an offscreen FBO) with soft directional key/fill/rim lighting and emissive bloom.
  - **Pass 3 (Overlays):** Toggleable wireframe sculpt bounding box, 3D voxel brush preview cursor, 24-joint rig overlay, and vertical height ruler (`1.75m / 70v`).
  - **Pass 4 (UI Composite):** RmlUi OpenGL3 renderer draws dark translucent glassmorphism panels directly over the viewport.
- **Canonical UI Visual Benchmark:**
  - Follow the clean spacing, dark glass panels, subtle cyan/blue active states, segmented toggles, and material swatch cards established in `references/standalone_studio_screens/` and `references/ingame_creator_screens/step2_hybrid_inheritance_tree_spectral_preferred.png`.

---

## 5. Non-Destructive Layer Stack & Rig Integrity

### Voxel Layer Stack (Bottom to Top)
1. `Base Body` (procedural mannequin or imported `.vox` base)
2. `Head & Face`
3. `Hair & Appendages` (antlers, wings, fins, ears, wisps)
4. `Modular Outfits & Armor` (socket-attached parts)
5. `Custom Sculpt` (3D Add/Subtract/Extrude/Smooth deltas)
6. `Voxel Paint` (per-voxel material & color overrides)

Each layer supports **Visibility Toggle**, **Lock**, **Clear**, and **Export as Standalone Modular Part** (with its attachment socket).

### 24-Joint Rig Integrity Validator (`StudioCore`)
Runs asynchronously after every sculpt stroke or part swap:
- **Voxel Budget Check:** Fails export if `total_shell_voxels > 20,000`.
- **Joint Bridge Warning:** Flags solid voxels rigidly spanning two non-adjacent or high-flexion bone zones across a joint pivot.
- **Orphan Voxel Check:** Runs a 6-neighbor flood-fill from torso root; flags disconnected floating voxels unless `allow_floating_voxels` is enabled on the project (e.g., for Spectral wisps or floating Rock crystals).

---

## 6. Automatic 4-Tier LOD Chain & Two-File Export Contract

### LOD Downsampling (2x2x2 Box Filter with Priority Rules)
- **LOD 0 (`2.5 cm`):** Source shell (~15k–20k voxels).
- **LOD 1 (`5.0 cm`):** 2x2x2 merge (~3.5k–5k voxels). Emissive and metallic/eye voxels win ties over matte/skin voxels to preserve silhouette and focal readability.
- **LOD 2 (`10.0 cm`):** 2x2x2 merge of LOD 1 (~800–1,200 voxels).
- **LOD 3 (`20.0 cm`):** 2x2x2 merge of LOD 2 (~150–250 voxels).

### Export Format 1: Editable Project / Preset (`.json`)
- Human-readable recipe conforming to `data/studio_project.schema.json` (`schema_version: "0.5.0"`).
- Stores metadata, scale, material palette overrides, modular socket attachments, and paths to binary layer delta blobs.

### Export Format 2: Compiled Engine Package (`.wolchar` Binary)
- Little-endian binary archive designed for instant GPU SSBO upload in `world-of-legend`:
  - `Header` (Magic `"WOLC"`, version `uint32`, flags, `lod_count = 4`, `voxel_size_cm = 2.5f`, bounding box).
  - `MaterialLUT` (up to 256 packed PBR/emissive material structs).
  - `RigAndSockets` (24 joint rest transforms + named attachment sockets).
  - `LODBlocks[0..3]` (Zstd/LZ4-compressed sparse 8x8x8 brickmaps per bone zone).

---

## 7. Acceptance Tests (Proof of Completion)
1. **M1:** Launching the app with no arguments displays the 70-voxel procedural placeholder facing `+Z` on the pedestal against the starry space skybox at >= 60 FPS; importing a MagicaVoxel `.vox` file converts Z-up to Y-up and grounds it at `Y = 0`.
2. **M2:** Swapping a modular part snaps cleanly to its named socket; editing a material's roughness/emissive values updates the viewport immediately; switching all 5 lighting presets visibly changes scene illumination.
3. **M3:** Drawing with `Symmetry X-Axis = ON` mirrors voxels accurately across `X = 0`; Undo/Redo cleanly reverts 50+ mixed brush/slider/material actions; bridging an elbow joint triggers `has_joint_bridge_warning = true`.
4. **M4:** Toggling LOD 0–3 displays all 4 downsampled tiers; exporting produces a schema-valid `.json` and a `.wolchar` binary that passes a round-trip loader test with identical voxel counts and valid rig integrity.
