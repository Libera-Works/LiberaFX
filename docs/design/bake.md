# Bake — pre-computed data (#110)

Status: format decided 2026-12-10 (domain batch, before RC). Related: #111 (SDF), #109 (Scalability),
[time-determinism.md](time-determinism.md), [field-kinds.md](field-kinds.md).

## 1. Decisions

1. **One container for every baked result: LFBK** (`.lfxbake` on disk, embedded unchanged in packages).
   A bake is deterministic: source (graph hash + bake settings) → bytes. It rides on the time and determinism
   contract (fixed 1/60 s steps from time 0).
2. **Kinds:** 1 Field Sequence (velocity grid frames: Simulation Field, Fluid 2D/3D readback), 2 Flow Map
   (2D velocity in a plane), 3 Point Set (frozen points), 4 SDF (3D distance, #111). One header for all.
3. **Baked data travels inside the package**, not as engine assets: every engine plays it the same way without an
   import step. (An optional export of a Flow Map as an engine texture can come later through #97 resources.)
4. **Runtime substitution by output name:** a baked Field is read through the same Field outputs as the live one
   (Velocity, Force, Influence, Inside, Distance). Stage 1: the **Simulation Field** gets solver **Baked**: it
   plays an LFBK Field Sequence instead of stepping, through the same velocity grid the live solver fills, so the
   CPU sampler and the GPU grid block (WorldField.lsl `LiberaWorldFieldGrid`) are unchanged.
5. **Staleness:** the header keeps the SHA-256 of the canonical source; the editor compares it with the current
   source and marks a stale bake.
6. **Scalability:** live vs baked is chosen per node (stage 2: a tier threshold on the live node).

## 2. LFBK layout (little endian, version 1)

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `LFBK` |
| 4 | 4 | u32 version = 1 |
| 8 | 4 | u32 kind (1 Field Sequence, 2 Flow Map, 3 Point Set, 4 SDF) |
| 12 | 4 | u32 channel count (1..4) |
| 16 | 4 | u32 value format (0 f32, 1 f16) |
| 20 | 12 | u32 dims x, y, z (Point Set: point count, 1, 1; Flow Map: z = 1) |
| 32 | 4 | u32 frame count (≥ 1) |
| 36 | 4 | f32 frame rate (frames per second; 0 for a single frame) |
| 40 | 4 | u32 flags (bit 0 loop) |
| 44 | 4 | u32 channel semantics, one byte per channel (`field::Semantic`; 0 Custom) |
| 48 | 24 | f64 ×3 box minimum (metres, the baked node's local space) |
| 72 | 24 | f64 ×3 box size (metres) |
| 96 | 8 | f64 maximum distance (SDF; 0 otherwise) |
| 104 | 32 | SHA-256 of the canonical source |
| 136 | 8 | u64 payload bytes |
| 144 | … | payload: frames in order; per frame cells x fastest, then y, then z; channels interleaved |

- Limits: dims ≤ 256 per axis and ≤ 2²⁴ cells per frame; frames ≤ 4096; payload ≤ 256 MiB. A reader refuses
  anything else (`InvalidBinary`).
- Grids use cubic cells (`size / dims` equal on the used axes); cell centres at `min + (i + 0.5) · cell`.
- Field Sequence: channels 3 (Velocity m/s) or 4 (Velocity + Density). Flow Map: 2 channels (Velocity in the
  plane's u, v axes). Point Set: see §2.1.
  SDF: 1 channel (Distance, metres), `maximum distance` clamps the stored range.

## 2.1 Point Set content (decided 2026-12-10)

A frozen Point Set keeps what the runtime builds a set from (Core's mesh view), so every Point Set read works on it
unchanged:

- Header: kind 3, dims = (point count, 1, 1) with the point count up to 2²⁴ (the 256-per-axis limit is for grids),
  frame count 1, frame rate 0, channel count 12 and semantics 0 (the layout is fixed by the kind), box = the points'
  bounds, maximum distance 0.
- Payload: 12 floats a point: position 3, normal 3, colour 4 (RGBA, linear), uv0 2, in the baked node's local space
  (metres, effect axes).
- After the payload: u32 primitive kind (0 points, 1 lines, 2 triangles), u32 index count, then the u32 indices
  (two a line, three a triangle; 0 for points). Primitive reads (surface sampling, line sampling) use them.
- Then the **named columns** (#116): u32 count (at most 16), and for each u32 name length, the name (an attribute name: letters, digits and
  `_`, at most 64, none of the built-in names, each once), u32 width (1 to 4) and that many floats a point. The block ends the file. A reader
  compares every count and length with the bytes that are left before it makes room for them.
- **Freeze** does not write user columns (Point Attributes beyond colour) yet; a set that needs them stays live. Cards whose points the
  converter has itself (`Converter/Cpu/BakedPoints.cs`) do.
- Source hash: the Point Set graph and its inputs; a set fed by engine data (Engine Mesh, Skeletal Mesh, Engine
  Spline, External Points) is frozen from the data the editor has at bake time (the connected engine's preview mesh),
  and the bake records that it came from engine data.

## 2.2 Vertex Animation content (#351, 2026-12-23)

A model that moves ([vertex-animation.md](vertex-animation.md)); effect axes, metres. Reader and writer:
`Core/include/liberafx/engine/Procedural/LbVertexAnimation.h`; the reader of the other kinds refuses it.

- Header: kind 5, value format 2 (u16, 0 to 65535 for 0 to 1; only for this kind), channel count 4, semantics 0, maximum distance 0,
  dims = (columns, 1, 1). *Vertices*: a column per vertex. *Pieces*: two columns per piece. Box = around every vertex in every frame,
  the resting mesh and the pivots.
- Payload, *Vertices*: place in the box (x, y, z), normal (octahedral, two numbers 0 to 254 with 127 as zero, the first in the high byte).
  *Pieces*: place of the pivot and size; then the rotation (x, y, z, w; -1 to 1 as 0 to 1).
- After the payload: u32 movement (0 Vertices, 1 Pieces), u32 vertex count, u32 index count, u32 piece count; 12 floats a vertex as
  in section 2.1 (the resting mesh); for *Pieces* 3 floats a piece (resting pivot) and a u32 a vertex (its piece); the u32 indices,
  three a triangle, whose cross product (b - a) x (c - a) is the outer side.
- Limits: 262,144 vertices, 65,536 pieces, 3,145,728 indices, 8,192 rows of 1,024 texels.

## 3. Stage 1 — done

- LFBK reader/writer in C# (`Editor/Services/Bake/BakeFile.cs`) and C++ (`Core/Source/Package/LbBake.h`, `liberafx_bake_tests`).
- Simulation Field **Play Baked** (`playBaked`, with the LFBK in the hidden `kLbBakedData` parameter, type `kLbBakedData`,
  base64, at most 64 Mi characters). The compiler writes solver 2 (Baked) followed by u32 length + LFBK into the
  package's Simulation entry; the live solver choice stays on the node so turning Play Baked off goes back to it.
  Playback picks the frame by effect time (hold the last, or loop) and blends linearly; it fills the same grid the
  live solver fills, so CPU sampling and the GPU grid block are unchanged (every engine plays it without new glue).
  Limits as the live grid: velocity (3) or velocity + density (4) channels, cubic cells, ≤ 64 a side, ≤ 32768 cells.
- Baker (`Editor/Services/Bake/FieldBaker.cs`): runs the graph headless (Play Baked ignored) at 1/60 s from 0 s and reads
  the grid after each recorded frame through `libera_spawnable_host_world_field_grid`. Settings on the node:
  `bakeSeconds` (≤ 120), `bakeFps` (a divisor of 60), `bakeLoop`. The source hash covers the graph without the
  bake's own parameters plus the settings; a mismatch shows "out of date". Same steps → same bytes (tested).
- Front ends: Node Properties **Bake** / **Clear Bake** (undoable), MCP `libera_field_bake`, CLI
  `LiberaFxConverter bake <project> <out.lfxbake> --field <name> [--seconds] [--fps] [--loop] [--native]`.
- Known: a recorded frame is the grid after the step at that time, which starts one 1/60 s step after the first
  bind (the same lag the live field has).

## 4. Stage 2 — Flow Map from a Field (done)

- Flow Map Field gets **Scale** (m/s a full RG value means; 0 to 1000; the still fluid that the Flow Map becomes multiplies its texture by it)
  and bake settings: `bakeField` (a World Field name), `bakeTime`, `bakeHeight` (the axis that is neither U nor V),
  `bakeResolution` (2–1024).
- `FlowMapBaker` runs the effect headless to `bakeTime` (1/60 s steps), samples the field's force on the rectangle
  through `libera_spawnable_host_world_field_sample` (texel centres; image row 0 = V minimum, matching the shader's
  `uv = (p - minimum) / size`), and writes an 8-bit RGBA PNG (RG = U, V / Scale × 0.5 + 0.5, B 0.5, A 1) plus an LFBK
  Flow Map (2 channels, m/s, `maxDistance` = Scale, source hash). Scale = the strongest component found; a Field
  that is stronger than 1000 m/s there is an error with that number.
- The PNG is not an engine asset until the engine imports it, so the bake sets Scale only; the author imports the
  PNG (linear) and points Texture at it. Writing straight into connected engines is later (#97 resources).
- Front ends: Node Properties **Bake Texture** (writes `<project>/Baked/<node>.png`), MCP `libera_field_bake`,
  CLI `bake <project> <out.png> --flow-map <node name>`.

## 4.1 Point Set freeze (done)

- Point Set Output gets **Use Frozen** (`useFrozen`) and the hidden `frozenData` (a Point Set LFBK, §2.1).
  `PointSetBaker.Freeze` compiles the effect with that output live, runs it headless to 0 s and reads the built set
  back through `libera_spawnable_host_point_set_freeze` (Core `point_set::freeze`); the source hash covers the
  Attribute graph without any frozen data.
- The compiler writes Point Set table source 8: u32 length + LFBK, u8 count, and for each named column of the LFBK, in its order, u8 the user
  column of the scope that it fills. Columns that nothing reads are left out. A library cannot hold named columns yet: its readers number them
  differently. The runtime builds the set once at load
  (`point_set::thaw`), so CPU and GPU particles, Fields and Topologies read it like any mesh set. Point Set Weight
  still applies; Point Attributes are already in the frozen colours.
- Refused: curves (stay live) and engine-fed sets (the editor has no engine data while baking).
- Front ends: Node Properties **Bake** / **Clear Bake**, MCP `libera_field_bake`, CLI `bake --point-set <name>`.

## 5. Later stages

- Fluid 2D/3D sequences from the engines' Fluid Field readback (64³ coarse grid) — engine work.
- SDF from meshes (#111).
