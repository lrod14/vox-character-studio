# NOW · M4 Runtime

- **Closed** — M3 Sculpting merged in PR #5 at 1258bab after approval.
- **Locked scale** — Studio v0.5 LOD 0 stays 0.025 m (70 voxels = 1.75 m). Reserve the 5.678 mm Hero Grid for v0.6. Carry explicit meters-per-voxel metadata in JSON and GPU-neutral .wolchar. No implicit rescaling or changes to World of Legend's native grid.
- **Goal** — Preview the current character live at LOD 0–3.
- **Done when** — Show the active level and 2.5, 5, 10 or 20 cm scale. Preserve placement, rigid binding and materials. Return to authored LOD 0 with edits intact.
- **Later M4 checkpoints** — Paired export, reload and verified World of Legend load.
- **Branch / PR** — feat/m4-runtime · [Draft PR #6](https://github.com/lrod14/vox-character-studio/pull/6)
- **Try it** — Run [Studio-LOD.cmd](Studio-LOD.cmd). Use F1–F4 or the viewport buttons. Sculpt and pick at LOD 0.

## Open items from independent QA

- **M1-01 · Save recovery** — An existing .tmp blocks saving to that filename. Use Save As with another name. Test interrupted saves without destroying recovery data.
- **M1-02 · JSON schema** — Describe and validate inline materials, sockets and layer bricks. Clarify optional rig integrity metadata.
- **M1-03 · Brick addressing** — Packing keys on bone and coordinate. Ensure consumers preserve all cells when multiple bones share one brick coordinate.
- **M1-04 · VOX coverage** — Import assumes root node 0. Test other root IDs and non-identity rotations. Saved heights must be 32–96 voxels.
- **M1-05 · Capture reporting** — Hidden capture logs still omit frame time and pacing mode. Keep these separate from visible performance measurements.
