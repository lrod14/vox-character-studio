# NOW · v0.7 Hero authoring

- **Direction** — Hero is primary for new authoring. Classic stays compatible at 25 mm. The pose-only preview proposal is superseded.
- **Goal** — Sculpt and paint a grounded 317-cell Hero at 5.678 mm, then reopen the edited JSON at native scale.
- **Done when** — Undo and redo restore fine details, the occupied shell stays within 125,000 cells, and Classic projects and WOLC v1 still work.
- **Skip for now** — Hero runtime packages, pose inspection and World of Legend integration.
- **Branch / PR** — feat/v0.7-hero-authoring · [PR #9](https://github.com/lrod14/vox-character-studio/pull/9)
- **Freeze** — Visual inspection passed including brush hover. Code frozen at 433b61a on Dec 31, 2026. Awaiting merge approval.
- **Audit** — Clean Release and CTest passed. Hero crest reopened with 99,980 shell cells, 24 joints and 10 sockets. Classic Solar JSON and WOLC v1 reopened. Both JSON schemas checked.
- **Edge checks** — Synthetic maximum shell, paint and cuts round-tripped, including compact fallback. Cancelled close and replacement with Hero parked, then restored the crest and undo history. Temporary build removed.
- **Review** — Gemini approved with no blockers. Minor concerns include extra initialization on cross-grid open, conservative discard prompts, near-limit error wording and slider flush ordering.
