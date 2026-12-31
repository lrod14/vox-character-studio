# Hero authoring feature review and delivery plan

Reviewed against v0.8.1, commit `4b332f0`, on 2026-12-31. Antigravity Gemini Helium challenged the product list. The PM checked the main findings against source and UI. This was a static review. Performance, frequency of misclicks and actual clipping rates remain unmeasured.

## What an artist can ship today

Hero supports a 317-cell mannequin, sculpt and paint, four preview LODs, eight independently editable slots, paired side targeting, sockets, undo, separate piece JSON and outfit JSON. Body and equipment have separate 125,000 and 300,000 cell limits. Classic retains VOX import and WOLC v1 export. Hero delivery ends at JSON. [Current controls and save workflow](QUICKSTART.md).

**Historical limitation through v0.8.2.** A worn piece preserves its visible finish. Editing that piece from the outfit reconstructs a sculpt layer without the original paint overrides. Outfits saved in v0.8.3 preserve newly equipped paint and sculpt separately. Legacy finishes remain composed.

## Implementation order

Rows 1–10 have implementations through v0.8.11. The PM queues subsequent rows for background implementation and hidden verification. File references below refer to the reviewed commit.

| Order | Artist problem and evidence | Implementation and acceptance check |
| --- | --- | --- |
| 1 · Fit inspection, v0.8.2 | Body checks omit other gear. Ghost cells enter picking. See [fit preview](../src/core/equipment.cpp#L384) and [pick list](../src/viewport.cpp#L265). | Show visible neighbors and the intersecting slot names. Count unique shared coordinates separately from body clipping. Test a pauldron against a breastplate. Hide the breastplate, replace the pauldron and toggle guides. No self-conflicts or guide hits. Intentional overlaps stay editable. |
| 2 · Protect edits | [Refit](../src/main.cpp#L353) regenerates both sides. [Edit equipped](../src/core/equipment.cpp#L240) reads composed cells. | Preview or confirm destructive rebuilds. Preserve separate sculpt and paint data with versioned reads for old composed pieces. Paint one arm, equip, save, reopen, edit and erase the paint to reveal its original color. Cancelled refit leaves both sides intact. |
| 3 · Continuous strokes | [Input](../src/main.cpp#L546) applies one click at a time. [Picking](../src/viewport.cpp#L199) scans visible cells. Widths stop at three cells. | Compare indexed picking with current hit results, including negative coordinates. Measure hover and stroke times on the same dense outfit. Interpolate drag samples, group each gesture into one undo, then add larger widths, line and fill. Drag fast across a seam with no gaps or paint on the far side. |
| 4 · Workspace controls | [Camera](../src/main.cpp#L552) pans vertically. Slot bounds [discard out-of-range cells](../src/core/sculpt.cpp#L178). | Add camera-relative pan, focus selection, orthographic views and a visible editable volume. Frame a weapon tip, show rejected cells and explain the reason before applying. |
| 5 · Materials | [Craft](../src/core/equipment.cpp#L201) starts with four materials and permits 32 per piece. [Assembly](../src/core/equipment.cpp#L426) allocates from 255 project IDs. | Add named swatches, duplicate, preset import and safe cleanup. Paint a fifth material, equip and remove repeatedly without leaking IDs or changing another slot. Reject overflow atomically. |
| 6 · Layers and selection | [Sculpt](../src/core/sculpt.cpp#L120) targets the first matching layer. Eye, lock and clear exist. Piece validation expects two layers. | After editable source persistence, add active layers, rename, duplicate, reorder, selection masks and extraction to socketed pieces. Hide a horns layer, undo a reorder and reopen with overlap order and paint intact. |
| 7 · Inspection | [Craft mode](../src/main.cpp#L63) skips live rig checks. [Bridge checks](../src/core/rig.cpp#L93) focus on sculpted geometry. | Show sockets, rigid bone colors, joint bounds, orphan warnings, lighting and LOD previews in Craft. Detect an elbow-spanning plate and locate a loose cell before equipping. Confirm previews cannot edit the project. |
| 8 · Fit refinement | [Body fit](../src/core/equipment.cpp#L385) uses front and back depth per column. An empty gap between limbs can look solid. | Compare true gaps and enclosed hollow bodies before changing rejection rules. Add three-axis socket nudges with undo. Test an open arch, a hollow torso and asymmetric paired armor. |
| 9 · Library and reuse | [Library](../src/windows.cpp#L50) is a JSON picker. [VOX import](../src/core/vox.cpp) builds a Classic project. | Add names, thumbnails, slot filters and explicit native-scale import previews. Find two similar helmets without opening both. Import a weapon with orientation, scale and socket confirmed before accepting. |
| 10 · Character creation | [Hero creation](../src/core/project.cpp#L315) starts with one body shape. | Offer neutral proportion presets and reusable base bodies. Check grounding, socket positions and existing outfit fit on two builds without changing voxel size. |
| 11 · Delivery and motion | [WOLC v1](../src/core/runtime.cpp#L273) requires Classic. [Pose controls](../include/studio_viewport_interface.hpp#L10) are declarations. | After authoring stabilizes, design a versioned Hero package. Reopen all four LODs with scale, materials and bones intact, keep Classic fixtures passing, then exercise posed joints and caps. Engine loading remains outside Studio scope. |

## Release safeguards

- Address edit preservation before adding more ways to change a piece. Coordinate schema changes with the [project schema](../data/studio_project.schema.json). Old composed gear cannot recover paint that was never saved.
- Test maximum painted outfits against the 64 MiB JSON limit. Measure save time and memory before changing storage. Keep failed writes recoverable and never replace a good file with an unreadable one.
- Carry forward cross-grid drag/drop verification, duplicate initialization, discard prompts, near-limit messages and slider commit ordering. Original Meridian fit failed inspection. The fitted editor passed its own checks.
- Keep the 5.678 mm Hero grid, rigid 24-joint binding, explicit scales and Classic compatibility. Each slice gets a running-build inspection. Independent freeze review follows visual approval.
