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
