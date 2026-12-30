# WOLC v1 runtime package

**Export pair** (Ctrl + E) writes a new .json and .wolchar with the same stem.
Use a folder that supports hard links, such as a local NTFS volume. Neither name
can already exist. Studio stages and verifies both files before publishing them.
Each file appears complete, but a power loss between the two links can leave
only the JSON. Keep that file and use a fresh name to retry.

Open the JSON to resume authoring with layers, cuts and equipment assignments.
Open the WOLC to edit the composed visible shell as a new base. Studio verifies
all stored levels against the decoded LOD 0 and regenerates previews after edits.
Old v0.5 JSON with only voxel_scale_cm remains readable. New saves also carry
meters_per_voxel. Conflicting scales fail to load.

## Wire format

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
