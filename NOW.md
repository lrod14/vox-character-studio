# NOW · M3 Sculpting

- **Closed:** M2 Assembly merged in PR #3 at 74c064c after visual approval and freeze review.
- **Goal:** Target a mannequin cell in Sculpt and add or subtract one rigid 2.5 cm voxel.
- **Done when:** Wireframe matches edits, undo/redo restores them, and JSON reload preserves the result alongside M2 assembly and materials.
- **Next within M3:** Other brushes, sizes, shapes, symmetry, full layer UI and live rig validation. Keep v0.5 scale. No Hero Grid conversion.
- **Checkpoint:** Pause for visual feedback before freeze or merge.
- **Branch / PR:** feat/m3-sculpting · draft

## Open items from independent QA

- **M1-01 · Save recovery** — An existing .tmp blocks saving to that filename. Use Save As with another name. Test interrupted saves without destroying recovery data.
- **M1-02 · JSON schema** — Describe and validate inline materials, sockets and layer bricks. Clarify optional rig integrity metadata.
- **M1-03 · Brick addressing** — Packing keys on bone and coordinate. Ensure consumers preserve all cells when multiple bones share one brick coordinate.
- **M1-04 · VOX coverage** — Import assumes root node 0. Test other root IDs and non-identity rotations. Saved heights must be 32–96 voxels.
- **M1-05 · Capture reporting** — Hidden capture logs still omit frame time and pacing mode. Keep these separate from visible performance measurements.
