# NOW · M2 Assembly

- **Goal:** Edit voxel materials live and compare the outfit under all five lighting presets.
- **Done when:** Color and surface changes preview immediately and survive JSON reload. All five environments change illumination.
- **Status:** M1 closed in PR #2 at c409c6d. User approved all M2 visual checks at 528ecd2, including picking, lighting and project reopen.
- **Try it:** Run [Studio-Assembly.cmd](Studio-Assembly.cmd) in this worktree. Equip a set, open Materials and select a lighting preset.
- **Freeze:** Independent Gemini review approved 528ecd2 with minor follow-ups. Fixed palette cleanup, emissive packing, material ranges and launcher freshness. Clean Release, core tests, JSON reopen and hidden GL launch passed. Merge requires explicit approval.
- **Branch / PR:** feat/m2-assembly · [PR #3](https://github.com/lrod14/vox-character-studio/pull/3)

## Open items from independent QA

- **M1-01 · Save recovery** — An existing .tmp blocks saving to that filename. Use Save As with another name. Test interrupted saves without destroying recovery data.
- **M1-02 · JSON schema** — Describe and validate inline materials, sockets and layer bricks. Clarify optional rig integrity metadata.
- **M1-03 · Brick addressing** — Packing keys on bone and coordinate. Ensure consumers preserve all cells when multiple bones share one brick coordinate.
- **M1-04 · VOX coverage** — Import assumes root node 0. Test other root IDs and non-identity rotations. Saved heights must be 32–96 voxels.
- **M1-05 · Capture reporting** — Hidden capture logs still omit frame time and pacing mode. Keep these separate from visible performance measurements.
