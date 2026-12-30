# NOW · M2 Assembly

- **Goal:** Inspect a combined eight-slot outfit on the 70-voxel mannequin.
- **Done when:** Each slot snaps to its named socket, swaps independently and survives JSON reload. Preserve M1 controls and rigid bones.
- **Status:** M1 approved and closed via PR #2 at c409c6d. User checked and approved all M2 headwear inspection points at 2ae90fb. Combined outfit inspected. Verified Assembly tab after closing and reopening via the dedicated M2 launcher.
- **Try it:** Run [Studio-Assembly.cmd](Studio-Assembly.cmd) in this worktree. Verify the M2 Assembly title, then choose Equip set.
- **Remaining M2 scope:** Full material editing and five lighting presets. Freeze audit and merge pending.
- **Branch / PR:** feat/m2-assembly · [draft PR #3](https://github.com/lrod14/vox-character-studio/pull/3)

## Open items from independent QA

- **M1-01 · Save recovery** — An existing .tmp blocks saving to that filename. Use Save As with another name. Test interrupted saves without destroying recovery data.
- **M1-02 · JSON schema** — Describe and validate inline materials, sockets and layer bricks. Clarify optional rig integrity metadata.
- **M1-03 · Brick addressing** — Packing keys on bone and coordinate. Ensure consumers preserve all cells when multiple bones share one brick coordinate.
- **M1-04 · VOX coverage** — Import assumes root node 0. Test other root IDs and non-identity rotations. Saved heights must be 32–96 voxels.
- **M1-05 · Capture reporting** — Hidden capture logs still omit frame time and pacing mode. Keep these separate from visible performance measurements.
