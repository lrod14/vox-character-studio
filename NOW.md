# NOW · M3 Sculpting

- **Closed:** M2 Assembly merged in PR #3 at 74c064c after visual approval and freeze review.
- **Goal:** Inspect live joint coverage, bridge warnings, disconnected cells and voxel budget.
- **Done when:** An elbow bridge and a detached voxel trigger warnings. Undo clears the corresponding warning.
- **Status:** Frozen for merge approval. Clean Release, CTest, both outfit JSON reloads and OpenGL launches passed. Keep v0.5 scale. No Hero Grid conversion.
- **Try it:** Run [Studio-Sculpt.cmd](Studio-Sculpt.cmd), open Rig and Sculpt, then add a width-3 cube across an elbow. Alt + drag orbits. Ctrl + Z / Y undo and redo.
- **Checkpoint:** Visual inspection complete. Gemini held 8353cd4 for paint protection. Fixed both findings and added regression tests. Hidden or locked paint blocks destructive edits. Clear removes unsupported visible paint and Undo restores it.
- **Rig:** Rest-pose coverage counts 22 weighted mannequin zones plus pelvis-derived root and chest-backed socket_back. Locate shows the first warning per type.
- **Branch / PR:** feat/m3-sculpting · [PR #5](https://github.com/lrod14/vox-character-studio/pull/5)

## Open items from independent QA

- **M1-01 · Save recovery** — An existing .tmp blocks saving to that filename. Use Save As with another name. Test interrupted saves without destroying recovery data.
- **M1-02 · JSON schema** — Describe and validate inline materials, sockets and layer bricks. Clarify optional rig integrity metadata.
- **M1-03 · Brick addressing** — Packing keys on bone and coordinate. Ensure consumers preserve all cells when multiple bones share one brick coordinate.
- **M1-04 · VOX coverage** — Import assumes root node 0. Test other root IDs and non-identity rotations. Saved heights must be 32–96 voxels.
- **M1-05 · Capture reporting** — Hidden capture logs still omit frame time and pacing mode. Keep these separate from visible performance measurements.
