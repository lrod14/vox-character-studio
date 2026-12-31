# NOW · v0.6 Hero Grid

- **Closed** — The user approved v0.6 on Dec 31, 2026. [PR #7](https://github.com/lrod14/vox-character-studio/pull/7) merged into `main` at `d709484` with the read-only Hero preview, cross-brick vertex AO and emissive bloom.
- **Hero** — The grounded mannequin measures 317 voxels × 5.678 mm (1.799926 m). The ruler agrees and the occupied shell stays within 125,000 voxels.
- **Classic** — Classic remains editable at 70 × 25 mm (1.75 m). Previewing Hero preserves edits and history. The rigid 24-joint rig, named sockets, JSON and WOLC v1 contracts remain unchanged.
- **Status** — M4 closed via [PR #6](https://github.com/lrod14/vox-character-studio/pull/6) at ef9f041. World of Legend integration remains outside scope and unverified.
- **Freeze** — Hero and lighting visually approved Dec 31. Code frozen at 67f0d63.
- **Independent review** — Gemini approved 2961eb0 with no blockers. Follow-up skips bloom for unused emissive materials and explicitly disables fullscreen culling. Classic view restoration and rounded height are intentional.
- **Checks** — Clean Release and CTest passed. Rebuilt after review, reran CTest and captured Hero plus Solar/Dusk JSON and WOLC reloads. Both JSON files passed schema validation. Temporary build removed.
- **Inspect** — Launch [Studio-Hero.cmd](Studio-Hero.cmd). Inspect Hero in Torso view, then Return to Classic, equip Solar and toggle Emissive bloom.
- **Next** — The roadmap ends at v0.6. The next milestone is open for selection.
