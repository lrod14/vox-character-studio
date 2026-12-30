# NOW · M4 Runtime

- **Closed** — M3 Sculpting merged in PR #5 at 1258bab after approval.
- **Locked scale** — Studio v0.5 LOD 0 stays 0.025 m (70 voxels = 1.75 m). Reserve the 5.678 mm Hero Grid for v0.6. Carry explicit meters-per-voxel metadata in JSON and GPU-neutral .wolchar. No implicit rescaling or changes to World of Legend's native grid.
- **Approved** — Live LOD preview, paired export and Studio reload passed visual inspection.
- **Scope decision** — Skip World of Legend integration for M4 at user request. Engine loading remains unverified.
- **Status** — M4 closed with user approval on 2026-12-30. Studio freeze at 475c3e6. Release build, CTest, schema checks, Solar and Dusk round trips, OpenGL reloads and temporary build cleanup passed.
- **Review** — Gemini found no blockers on bfe2de0. Follow-up tests cover extension handling and shared rigid bricks. The freeze also corrected LOD reduction and material tie priority. Earlier v1 packages remain readable.
- **Branch / PR** — feat/m4-runtime · [PR #6](https://github.com/lrod14/vox-character-studio/pull/6)
- **Try it** — Run [Studio-LOD.cmd](Studio-LOD.cmd), equip Solar, use Ctrl + E with a fresh name and open each file. See [WOLC v1](docs/WOLC.md).

## Independent QA debts closed after fixes and regression checks

- **M1-01 · Save recovery** — Stale .tmp files previously blocked saves. Private staging now preserves interrupted data and allows a retry.
- **M1-02 · JSON schema** — Added missing inline material, socket and brick constraints. Optional rig summaries are advisory.
- **M1-03 · Brick addressing** — Verified two bones sharing a brick coordinate through JSON, preview, rig checks, picking, editing and undo.
- **M1-04 · VOX coverage** — Replaced the node 0 assumption. Tested root 77, a quarter turn, malformed rotation and the 32–96 save boundaries.
- **M1-05 · Capture reporting** — Added missing frame times and pacing labels. Hidden captures request uncapped rendering and stay separate from visible results.
