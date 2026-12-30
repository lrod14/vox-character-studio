# NOW · M1 Workstation freeze

- **Goal:** Inspect a grounded 70-voxel (1.75 m) mannequin in Starry Space, import VOX and reopen editable JSON.
- **Status:** User approved the visuals on 2026-12-29. Independent QA approved with open items below. Awaiting merge approval.
- **Try it:** Run [studio.cmd](studio.cmd) for the pedestal, ruler, orbit and zoom. See [controls and import limits](docs/QUICKSTART.md).
- **Done when:** The visible workstation meets 60 FPS (16.7 ms/frame) with vsync requested and idle pacing enabled. RTX 5070 at 1600 × 1000 showed 65–66 FPS (15.2–15.4 ms/frame) in that mode. Actual refresh cap unverified.
- **Checked:** Clean Release build and hidden-window launch passed. Core tests verified 4,816 shell voxels at Y=0–69, VOX axes and grounding at original scale, normalization to 70, truncated input rejection and JSON reload with material roughness after removing the source VOX.
- **Branch / PR:** docs/m1-freeze · M1 baseline 23247e5 was already on main. PR #1 changed documentation only.
- **Skip for now:** M2 assembly starts in a fresh thread after M1 closes. Sculpting, rig validation, LODs and runtime export remain M3–M4.

## Open items from independent QA

- **M1-01 · Save recovery** — An existing .tmp blocks saving to that filename. Use Save As with another name. Test interrupted saves without destroying recovery data.
- **M1-02 · JSON schema** — Describe and validate inline materials, sockets and layer bricks. Clarify optional rig integrity metadata.
- **M1-03 · Brick addressing** — Packing keys on bone and coordinate. Ensure consumers preserve all cells when multiple bones share one brick coordinate.
- **M1-04 · VOX coverage** — Import assumes root node 0. Test other root IDs and non-identity rotations. Saved heights must be 32–96 voxels.
- **M1-05 · Capture reporting** — Hidden capture logs still omit frame time and pacing mode. Keep these separate from visible performance measurements.
