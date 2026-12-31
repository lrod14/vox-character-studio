# NOW · v0.6 Hero Grid

- **Goal** — Offer an explicit Hero Grid mannequin alongside Classic as a read-only preview. Keep Classic edits and history in memory.
- **Done when** — Hero stands grounded at 317 voxels × 5.678 mm (1.799926 m), the ruler agrees and the occupied shell stays within 125,000 voxels.
- **Keep** — Rigid 24-joint segments and named sockets. Classic remains 70 × 25 mm (1.75 m) with existing JSON and WOLC v1 contracts.
- **Status** — M4 closed via [PR #6](https://github.com/lrod14/vox-character-studio/pull/6) at ef9f041. World of Legend integration remains outside scope and unverified.
- **Freeze** — Hero and lighting visually approved Dec 31. Code frozen at 67f0d63 pending merge approval.
- **Independent review** — Gemini approved 2961eb0 with no blockers. Follow-up skips bloom for unused emissive materials and explicitly disables fullscreen culling. Classic view restoration and rounded height are intentional.
- **Checks** — Clean Release and CTest passed. Rebuilt after review, reran CTest and captured Hero plus Solar/Dusk JSON and WOLC reloads. Both JSON files passed schema validation. Temporary build removed.
- **Inspect** — Launch [Studio-Hero.cmd](Studio-Hero.cmd). Inspect Hero in Torso view, then Return to Classic, equip Solar and toggle Emissive bloom.
- **Branch / PR** — feat/v0.6-hero-grid · [PR #7](https://github.com/lrod14/vox-character-studio/pull/7)
