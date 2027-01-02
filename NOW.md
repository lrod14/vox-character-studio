# NOW · World of Legend M04 preparation
- **Locked** — [Game main at 91bed29](https://github.com/lrod14/world-of-legend/blob/91bed29/NOW.md) confirms Hero at 5.678 mm per cell, Alden 317 cells (≈1.80 m). No rescaling. Only Classic uses 25 mm.
- **Game report** — [M04 #29](https://github.com/lrod14/world-of-legend/pull/29) merged at `0a6db02` with `paintLinear`. The game PM reports the user saw Neutral live and approved it. Playable movement remains unverified.
- **Original trial** — At `46f7007` both Aldens loaded opt-in in Neutral at fixed LOD 0. The game team reported matching counts at all four stored levels.
- **Goal** — Document [trial limits and next checks](docs/WOLC.md#world-of-legend-m04-handoff) on `docs/wol-integration-prep` · [draft #40](https://github.com/lrod14/vox-character-studio/pull/40). Studio M4 remains export, four LODs and Studio reload.
- **Guidance** — Treat Alden paint as sRGB. Compound Euler order remains proposed pending a noncommuting fixture. Poses, rotated attachments and runtime LOD switching remain unverified.

## [Preview 8 Alden closeout](https://github.com/lrod14/vox-character-studio/blob/675a411/NOW.md)
- **Decision** — User approved the inspected Casual result and all five PRs for merge.
- **Freeze** — Combined tree `bedac952` passed a clean x64 Release build, CTest (1/1) and ten hidden launches with absolute paths. JSON and WOLC matched on shells and joints across all four LODs for Alden, Casual and Rowan.
- **Known issue** — Four checks fail with bare filenames.
- **Character** — [#34 Alden](https://github.com/lrod14/vox-character-studio/pull/34) on `t3/preview-8-sculpt-the-reference-human`. Rowan guided proportions and stepped anatomy. Neutral skin replaces painted lighting.
- **Studio** — [#35 Soft studio and floor](https://github.com/lrod14/vox-character-studio/pull/35) and [#37 preset picker and four views](https://github.com/lrod14/vox-character-studio/pull/37).
- **Outfit** — [#39 fitted white tee and gray cargos](https://github.com/lrod14/vox-character-studio/pull/39) supersedes further Iron Guard refinement. Keep the earlier work in history.
- **Dependency** — [#36 segmented equipment and joint coverage](https://github.com/lrod14/vox-character-studio/pull/36) supplies the [Casual reader and posed rendering contract](docs/WOLC.md#preview-8-casual-compatibility). Check bare and dressed Alden in Neutral, Walk and Combat with and without rig debug.
- **Accepted cosmetics** — Minor sleeve, shoulder and cuff exposure, stepped heel, olive fabric at the rear and specks in Walk remain.
- **Unverified at Preview 8 closeout** — Physical input, native file dialogs and World of Legend integration. Similar Hero pitch alone does not establish runtime compatibility.
- **Keep** — Hero 317 cells at 5.678 mm, 125,000 body cells maximum, Classic 25 mm, 24 rigid joints and sockets, editable JSON and WOLC v1/v2.
- **History** — [Preview 7 results and review notes](https://github.com/lrod14/vox-character-studio/blob/40deabf/NOW.md) stand. Meridian missed fit and sizing with 129 blocked at rest and 39 new Walk clips. The painted crest left just 155 editable cells.
- **Carry forward** — [Earlier risks and refresh misses](https://github.com/lrod14/vox-character-studio/blob/0641f53/NOW.md) include cross-grid initialization, discard prompts, near-limit errors, slider flush ordering and unused entries counting toward 255 material IDs.
