# NOW · v0.8 Hero Assembly

- **Closed** — v0.7 Hero authoring passed visual inspection and audit. PR #9 merged at 294115d.
- **Carry forward** — Extra initialization on cross-grid open, conservative discard prompts, near-limit error wording and slider flush ordering. Cross-grid drag/drop remains unverified.
- **Verdict** — Preset-only acceptance superseded. Meridian failed visual fit and sizing. The painted crest left just 155 cells for edits.
- **Goal** — Craft reusable equipment independently, preview on the actual Hero and optionally equip.
- **Checkpoint** — Fit or sculpt a chest piece, paint, save, reopen, adjust fit, equip and remove without losing body edits.
- **Keep** — Native 317-cell Hero at 5.678 mm, 125,000 body cells plus 300,000 equipment cells, rigid sockets and Classic compatibility.
- **Next in v0.8.1** — Multi-slot crafting, assembly, equipment library and per-piece materials.
- **Chest checkpoint** — Studio-Equipment.cmd opens a fitted draft. Save separately before equipping. Refitting rebuilds the shell and can be undone.
- **Freeze** ? Clean Release, CTest and OpenGL launch passed. Verified 300,000 equipment cells alone and equipped, overflow rejection, legacy reload and Classic coverage.
- **QA** ? Gemini held for standalone rig accounting and JSON validation limits. Fixed both and reran local tests. Clipping checks cover the body, not neighboring gear.
- **Next** — User approved chest crafting and merge. Start v0.8.1 independent editing for all remaining slots.
- **Skip for now** — Hero runtime export, pose preview and engine integration.
- **Branch / PR** — feat/v0.8-hero-assembly · [PR #10](https://github.com/lrod14/vox-character-studio/pull/10)
