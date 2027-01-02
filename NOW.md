# NOW · Preview 7 closeout
- **Merged** — [#29 Studio UI](https://github.com/lrod14/vox-character-studio/pull/29), [#30 Rowan](https://github.com/lrod14/vox-character-studio/pull/30) and [#32 viewport lighting](https://github.com/lrod14/vox-character-studio/pull/32) landed on main. No next feature or milestone selected.
- **Freeze** — Main at `2ce9b7e` and Preview 7 at `355c843e` share the exact Git tree `8999ef9e`. A fresh Release build and CTest passed. Gemini review passed with notes.
- **Postmerge** — All six hidden smoke checks passed. Physical input and native file picker acceptance remain unverified.
- **Sample** — Open [Rowan of the Hollow](assets/Rowan.json) and choose Face or Full body. Body uses 120,673 of 125,000 cells and gear uses 57,040 of 300,000.
- **Rowan fit** — Zero shell clips in Neutral, Walk and Combat. Save/reload passed across four LODs. All 24 joints validated.
- **Review notes** — Project Home closes when opening an incompatible Classic piece. Exporting a copy leaves the project marked dirty. Rowan includes unused material definitions.
- **Prior misses** — Meridian failed visual fit and sizing, with 129 blocked at rest and 39 new shell clips in Walk. The painted crest left only 155 cells for edits.
- **Carry forward** — [Prior risks and refresh misses](https://github.com/lrod14/vox-character-studio/blob/0641f53/NOW.md) include cross-grid initialization, discard prompts, near-limit errors, slider flush ordering and unused entries counting toward 255 material IDs.
- **Keep** — Hero 317 cells at 5.678 mm, Classic 25 mm, rigid joints and sockets, editable JSON, Classic WOLC v1 and Hero v2. Game integration remains out of scope.
