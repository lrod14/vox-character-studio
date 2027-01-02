# Agent Workflow, Guardrails & Cross-Project Contracts

Keep this file short, authoritative, and read on every task. Active truth lives in Git, GitHub PRs, and `main` docs—not long chat histories.

## 1. The 3-Phase Rhythm (Default Workflow)

1. **Kickoff — once per milestone (`NOW.md`, ≤ 20 lines):**
   Start every new milestone in a **fresh thread**. Read `AGENTS.md`, `NOW.md`, and `git status`—nothing else unless the task specifically needs it.
   ```md
   # NOW · <Milestone Name>
   - **Goal:** <one playable or visible outcome>
   - **Done when:** <2–3 plain-English checks>
   - **Skip for now:** <deferred tests, polish, extra features>
   - **Branch / PR:** <branch> · <PR URL or draft>
   ```
2. **Daily Build Loop — 90% of work (Direct to Lead Engineer):**
   Work in tight 3-part requests: **Goal** (one specific thing) / **Must keep or check** (build + screenshot/launch) / **Skip for now**. Let the user inspect or test for 2 minutes before adding extra audits.
3. **Milestone Freeze & Audit — 10% (Once at the end):**
   Only after the user approves the working result: run the one real audit (clean build, relevant tests, save/reload check, temp cleanup) plus **one fresh cross-model `QA / Adversarial Reviewer`** (opposite provider from the implementer) tasked strictly with challenging the PR diff against `AGENTS.md`, `NOW.md`, locked contracts, edge cases, and unverified claims. Finalize the PR, merge after approval, update `NOW.md`, and open a **fresh thread**.

**Context-rot & thread hygiene ceiling:** Rotate to a fresh thread with a ≤10-line handoff at milestone end or around **~300–400 items**. Keep coordinator/PM threads concise—don't dump raw tool logs into them.

**Decision-change & superseded-thread rule:** Whenever a direction or policy changes, record the locked/rescinded decision in `NOW.md` (or `AGENTS.md`) *once* first, then immediately cancel/settle any superseded threads so stale async questions can't restart obsolete work.

**Model Tier Table (active T3 models):**

| Tier | Provider / Model (Effort) | Use for |
| --- | --- | --- |
| Heavy / flagship | `codex`: `gpt-6.3-astra` (`medium`/`high`) or `antigravity`: `gemini-helium` (`high`) | Architecture, hard C++/shader bugs, complex refactors, planning |
| Balanced / daily build & review | `codex`: `gpt-6.3-astra` (`medium`) or `antigravity`: `gemini-helium` (`medium`) | Normal feature slices, PR prep, adversarial reviews |
| Light / fast | `codex`: `gpt-6.1-terra` (`low`), `gpt-6.2-sol` (`low`), `gpt-6-luna` (`low`/`medium`), or `antigravity`: `gemini-4-hydrogen` (`medium`) | Read-only surveys, inventories, doc/config checks, trivial edits |

Never default all sub-agents to flagship `gpt-6.3-astra` at `high` effort; only use `xhigh`/`max`/`ultra` when justified.

**4 Token-Burn Red Flags (stop and redirect if unasked):**
- Creating numbered receipt folders, hash farms, or heavy test rigs during ordinary coding.
- Spinning up sub-agents for 1-file edits or compile fixes.
- Writing huge status docs instead of showing a running build and screenshots.
- Chasing a tiny hitch or 1-px mismatch before the main feature works end-to-end.

## 2. GitHub, Branches & PRs (`One Thread = One Branch = One PR`)

- **Protect `main`:** Never commit or push feature, engine, asset, or doc changes directly to `main`. Keep `main` always buildable and runnable.
- **One thread, one branch, one PR:** Branch from `origin/main` (or the explicitly named parent branch for stacked work), e.g., `feat/<topic>`, `fix/<topic>`, `docs/<topic>`. Open a draft PR early (`gh pr create --draft`) or a ready PR for review. Check for an existing PR first (`gh pr list --head <branch>`).
- **Push only your branch:** `git push -u origin <branch>`. **NEVER run `git push --all` or `git push --mirror`.**
- **Approvals:** Never merge, close, force-push, or delete branches without explicit user approval. Never disturb parked or uncommitted user files unless explicitly scheduled.
- **PR body:** Fill out `.github/pull_request_template.md` (if present) with clear screenshots/clips, test results, and any open technical debt IDs.

## 3. Git LFS, Storage & Windows Hygiene

- **Git LFS** (`.gitattributes`): Track large binaries (`*.vox`, `*.wolchar`, `*.wol`, `*.glb`, `*.blend`, `*.mp3`, `*.wav`, `*.ogg`, `*.m4a`). Before committing tracked binaries, confirm `git check-attr filter -- <path>` shows `lfs` and working-tree files are real binaries (not `~130`-byte pointers). After any `git lfs migrate`, run `git lfs checkout` and re-verify.
- **Never stage unsmudged LFS pointers.**
- **Keep raw packs & archives outside Git:** Store heavy raw exports, review dumps, and cold backups outside the repo (e.g., dedicated local/external archive drives). Keep `output/`, `runs/`, `*.sqlite`, and local user config files ignored in `.gitignore`.
- **Windows PowerShell 5.1:** Do not use `&&`/`||` chaining or bash flags (`rm -rf`, `head -n`, `grep`); use PowerShell cmdlets and `;` with `$LASTEXITCODE` checks.
- **Secrets:** Never ask for or paste API keys/tokens in chat; use environment variables or secure secret prompts.

## 4. Governance & Visual Honesty

- **Roadmap & Policy:** Consult `ROADMAP.md` (and `TECHNICAL-DEBT.md` / `BENCHMARK-POLICY.md` if present on `main`) before changing scope, deferring work, or closing a milestone. Carry open debt IDs forward; preserve original verdicts and never turn a miss into a pass by deferring it.
- **Honest perf reporting:** Always pair FPS numbers with frame time (`ms`) and explicitly label whether a capture is vsync/refresh-capped or uncapped.
- **Screenshots:** Share in-progress screenshots in chat at meaningful visual milestones so the user can steer early. **Label every image honestly:** concept art, offline render, or capture of a running build.
- **Sub-agents:** Authorized for genuinely independent work, testing, or review—not trivial 1-file edits. Match model tier to the task (table above). Review and integrate their work before reporting completion.

## 5. Shared Cross-Project Compatibility Contracts

Keep these contracts aligned so the **Standalone Voxel Character Studio** and **World of Legend** plug together without conversion hacks:

- **Core Isolation & Renderer API:** Keep pure C++20 data/voxel logic (`StudioCore`) decoupled from windowing, graphics APIs, and UI frameworks (RmlUi). `vox-character-studio` uses **OpenGL 4.6 Core + GLSL** via `IStudioViewport`, while `world-of-legend` uses **D3D11 + HLSL** (`src/renderer.hpp`, `region/shaders/*.hlsl`). Both `StudioCore` and `.wolchar` must remain GPU-API-neutral for game M04 integration.
- **Voxel scale** — The [Hero grid](ROADMAP.md#v06-hero-grid) uses 5.678 mm per LOD 0 cell. Alden stands 317 cells tall (≈1.80 m), matching the [game’s Hero scale](https://github.com/lrod14/world-of-legend/blob/91bed29/AGENTS.md) without rescaling. Classic alone uses 25 mm (70 cells at 1.75 m). Preserve both grids and the game's independent world scales. The [game M04 importer](docs/WOLC.md#world-of-legend-m04-handoff) merged at `0a6db02` with opt-in Neutral rendering at fixed LOD 0 for bare Alden and Casual. Playable movement, posed rendering and rotated attachment parity remain unverified.
- **Coordinate System:** OpenGL Default — Right-Handed, `+Y` Up, `+X` Right, `-Z` Forward. Characters stand grounded at `Y = 0` facing `+Z` toward the camera; X-symmetry mirrors across `X = 0`. Convert external Z-up formats (e.g., MagicaVoxel `.vox`) on import.
- **Articulated Micro-Voxel Rigging:** Use **rigid articulated micro-voxel segments (`100%` single-bone weights, `0.0%` blended triangles) + stepped-voxel joint caps** on the shared 24-joint rig and named attachment sockets (`socket_head`, `socket_chest`, `socket_back`, etc.)—never stretch a single merged voxel shell with linear blend skinning.
- **Two-File Asset Bridge:** Authoring tools export both (1) versioned human-readable `.json` presets/projects and (2) compiled `.wolchar` runtime packages (sparse 8×8×8 brickmaps across LOD 0–3, Material LUT, rig/socket metadata) with zero game-specific logic (heritage, stats, professions) baked into standalone authoring tools.
- **Standard Lanes:** `Lead Engineer` (C++ core/renderer), `Character Creator` (rigs/motion/archetypes), `Asset Creator` (modular kits/props/materials), `QA / Adversarial Reviewer` (fresh cross-model diff audit at freeze), `Project Manager` (kickoff, cross-lane review, PR governance).