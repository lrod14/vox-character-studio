# WOLC runtime packages

**Export pair** (Ctrl + E) writes a new .json and .wolchar with the same stem.
Use a folder that supports hard links, such as a local NTFS volume. Neither name
can already exist. Studio stages and verifies both files before publishing them.
Each file appears complete, but a power loss between the two links can leave
only the JSON. Keep that file and use a fresh name to retry.

Open the JSON to resume authoring with layers, cuts and equipment assignments.
Open a Classic WOLC to edit the composed visible shell as a new base. Studio verifies
all stored levels against the decoded LOD 0 and regenerates previews after edits.
Old v0.5 JSON with only voxel_scale_cm remains readable. New saves also carry
meters_per_voxel. Conflicting scales fail to load.

## Hero v2

Version 2 selects the 317-cell Hero grid. It requires binary32 0.5678 cm
and 0.005678 m, four levels and the cascade flag. The remaining fields
follow the v1 layout below. Joint order and parents stay fixed. Absolute
pivots use integer Hero RigPivot coordinates stored as floats. Rest rotations
are zero. The ten standard sockets must retain their parent joints. Extra
mounts such as socket_hair are allowed. Offsets and local rotations survive.
Hero text must be valid UTF-8 without ASCII control characters.

Only in the v2 LOD 0 record, bit 9 of the u16 index marks visible equipment.
Bits 0 through 8 address the brick. Bits 10 through 15 are zero. Cuts remove
ownership, geometry replaces it and paint preserves it. Coarser levels omit
the bit. It has no effect on material or binding votes. Studio checks 125,000
body and 300,000 equipment cells independently before composition and again
on visible LOD 0 at load. All levels are bounded by 425,000 cells. Studio
limits packages to 32 MiB and Hero LOD 0 to 60,000 bone/brick pairs.

Studio verifies canonical bricks, bindings, bounds, scale, sockets, joint
coverage and all reductions. The composed shell cannot recover hidden panels
or establish source connectivity across socket gaps. Studio checks those
layers before export. Hero runtime previews are read-only. Use the paired
versioned project JSON for editing. Poses and temporary caps stay out of
both files. Engine loading and grid conversion remain outside Studio scope.

## Preview 8 Casual compatibility

Use Studio with #36 for the editable Casual assets from #39 (`620cadf`).
The minimum binding support is `8d09d7c`, including the earlier limb changes
in `1e267ff`. Use `9048758` for the full posed preview described below.
The asset branch alone contains only JSON. Alden-Casual uses schema 0.8.7
and Tee, Sleeves and Cargos use 0.8.0. These versions describe the encoding.
They do not guarantee that an editor accepts every rigid binding.

Preview 7 (`40deabf`) recognizes both versions. Opening the outfit fails
during embedded source validation (`validatePieceSource` → `aligned` →
`PieceCell`) before the loaded project replaces the current one. Standalone
pieces can decode, but Craft checks fit before opening a draft. The old
chest rule requires bone 4 and Y ≥ 165. Tee extends the chest volume down
to Y = 154 under the new rule and uses bones 1–4. Cargos uses pelvis and
thigh bindings beyond the old leg defaults. Sleeves uses the existing
arm defaults (8 and 12). The new reader still accepts legacy chest plates.
Older editors reject unsupported fits without stripping cells or rewriting
the source. Keep the original JSON and open it with the updated reader.

## Posed Hero rendering

For Walk and Combat, call `BuildArticulatedLod(project, tier)` on the editable
Hero or decoded WOLC v2 preview. Draw both `shell.cells` and `joints` with
the same rig and LOD scale, applying each voxel’s own rigid bone transform.
Derive ground contact from the shell alone. Two bones can occupy the same
bind-space coordinate across maps. Combining them by coordinate discards
geometry that closes gaps when the bones move apart.

Budget for a separate transient layer (+104,306 joint cells for Casual at
LOD 0). Regenerate it per level. It consumes rendering resources but adds
no authored cells, stored bricks or changes to the JSON or WOLC wire format.
A shell-only consumer can read the package but will miss the joint closure.
World of Legend rendering remains unverified.

## Classic v1 wire format

Little-endian scalars, no struct padding. Float means IEEE binary32.
Text is a u16 byte length followed by UTF-8 bytes without a terminator.
Triples are XYZ in right-handed model space, +Y up and +Z facing forward.

| Section | Fields in stream order |
| --- | --- |
| Header | ASCII WOLC, u32 version 1, u32 flags (bit 0 allows floating cells, bit 1 selects cascaded LODs), u32 level count 4, float 2.5 cm, float 0.025 m |
| Model | Inclusive LOD 0 cell minimum and maximum as two i32 triples, u16 authored height in cells, text asset name |
| Materials | u8 count, then each nonzero u8 ID, eight floats (RGB, roughness, metallic, emissive, translucency, jitter), text key, name and category |
| Rest pose | u32 count 24, then each i32 parent (-1 for root), float triple absolute pivot in LOD 0 units, float triple Euler degrees (zero in v1) |
| Sockets | u8 count, then text ID, u8 parent joint, i32 triple local offset in LOD 0 units, float triple local Euler degrees |
| Levels 0 through 3 | Each has float meters per voxel, u32 occupied count, u32 raw bytes, u32 compressed bytes and one raw LZ4 block |

New writers set bit 1. Each 2×2×2 reduction votes on material and bone together.
Emissive samples win count ties, followed by metallic and eye details, then
ascending material and bone IDs. Earlier v1 packages with bit 1 clear are
checked with the original direct LOD 0 vote. On open, Studio regenerates
their coarse previews with the current filter. Authored LOD 0 stays intact.

Each decompressed block starts with a u32 brick count. Each brick stores a u8
bone ID, i32 coordinate triple, u16 occupied count and that many records.
Each record stores a u16 index (x + 8y + 64z), u8 material ID, u8 jitter and
u8 flags. Index components are local to the 8-cubed brick. The global cell
is 8 times the brick coordinate plus the local coordinate. Multiply by the
level's meters per voxel for the lower corner. Keep joint and socket units at
LOD 0 across levels. World of Legend retains its native grid.

The brick key includes both bone and coordinate. Different bones may share
a brick coordinate but never an occupied cell. Writers order bricks by bone
then signed XYZ, and records lexicographically by local XYZ. Studio v1 checks
canonical ordering and exact agreement with BuildLodPreview. Rest heights and
parents follow data/sockets_and_rig.json. Lateral and depth pivots use the
Studio mannequin as the reference pending engine verification.
