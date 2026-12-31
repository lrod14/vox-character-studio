# Voxel Character Studio roadmap

## v0.5.0

1. **M1 · Workstation** — Windows host, viewport, procedural mannequin, MagicaVoxel import and editable JSON.
2. **M2 · Assembly** — Socket snapping, modular kit selection, material editing and five lighting presets.
3. **M3 · Sculpting** — Brushes, symmetry, layer editing, command history and live rig validation.
4. **M4 · Runtime** — Four LODs, paired JSON and WOLC export, and Studio package reload. World of Legend integration is outside the approved M4 scope.

See [the handoff](docs/HANDOFF.md) for acceptance criteria and [the specification](docs/ARCHITECTURE_AND_UX_SPEC.md) for the shared contracts.

## v0.6 Hero Grid

- **Hero scale** — At **5.678 mm** per voxel, a standard hero stands **317 voxels** tall (≈1.80 m).
- **LOD 0 budget** — Cap each hero at **125,000 occupied shell voxels**.
- **Vertex AO and bloom** — Refine per-vertex ambient occlusion (AO) to keep shading continuous across brick boundaries. Add bloom around emissive voxels.

## v0.7 Hero authoring

Hero becomes the default for new projects. Sculpt and paint at native scale, undo and redo, and round-trip versioned JSON. Keep Classic creation and WOLC v1 compatible. Never convert implicitly.

## v0.8 Equipment workspace

Craft reusable pieces independently from the Hero. Start with chest fitting, sculpting, painting, independent saves and optional equip. In v0.8.1 extend to multi-slot crafting, assembly, a library and per-piece materials. The 125,000-cell limit covers the body. All equipped pieces share a separate 300,000-cell allowance.

In v0.8.2, inspect a Hero draft against visible worn gear. Shared cells are advisory. Body clipping still blocks equip. See the [feature review and implementation plan](docs/FEATURE-REVIEW.md).

In v0.8.3, preserve equipment paint through outfit edits and confirm destructive shell rebuilds.

In v0.8.4, add indexed surface picking, freehand and straight strokes, wider brushes and bounded paint fill.

In v0.8.5, focus individual cells, pan in the camera plane, switch projections and inspect editable slot bounds and rejected brush cells.

In v0.8.6, create named swatches, import individual bundled finishes and safely clean unused materials across Hero and piece palettes.

In v0.8.7, organize Hero and draft sculpts into layers, mask brush edits and extract selected geometry to a socketed piece JSON.

In v0.8.8, inspect rigid bindings, sockets, joint bounds, elbow bridges and loose cells in Craft and on the Hero. Preview four LODs and lighting without editing.

In v0.8.9, distinguish exterior passages from sealed rest-pose interiors. Move and reset socket placement on X, Y and Z, independently for paired armor. Keep overlapping gear advisory and preserve offsets across draft and outfit saves.

In v0.8.10, name and browse reusable equipment, compare geometry thumbnails and preview fit. Confirm native Hero VOX orientation, dimensions and socket placement before opening a draft. See the [library workflow](docs/QUICKSTART.md#find-and-preview-a-saved-piece).

In v0.8.11, [preview and reuse neutral Hero bases](docs/QUICKSTART.md#create-a-reusable-hero-base) with adjustable torso and hip profiles. Keep native height, rigid joints and equipment geometry fixed. Check saved armor on each body before equipping.

In v0.8.12, [export a Hero pair and inspect rigid poses](docs/QUICKSTART.md#deliver-and-inspect-a-hero). Reopen WOLC v2 at four levels, retain Classic v1 and use the paired JSON for editing. Neutral, Walk and Combat support visual checks.

## Beyond v0.8
1. Extend fine sculpting and layer workflows, then check rigid joints, seams and attachments.
2. Keep World of Legend integration and posed collision validation separate.
