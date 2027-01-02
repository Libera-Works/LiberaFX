# SDF Field (#111)

A signed distance field as a World Field kind. Collision, sticking to a surface, flowing along it and inside
tests all read the same thing: the distance to a surface and its normal.

## 1. Meaning — same as the engine's External shapes

An SDF Field samples like Collect External Shapes, so every World Field reader works on it unchanged:

| Sample | SDF Field |
| --- | --- |
| Distance | signed distance to the surface, negative inside (metres, world scale) |
| Inside | 1 when the distance is ≤ 0 |
| Direction | the outward normal (the distance's gradient) |
| Nearest | the closest surface point, `p − normal × distance` |
| Influence | 1 inside, `1 − distance / Radius` out to Radius (the reach), 0 beyond |
| Count | 1 within the reach, else 0 |
| Force | by Force mode, × Strength × Influence (below) |

Distance, Direction and Nearest are filled everywhere (an SDF is known in all space), not only within the
reach, so `SDF Distance` reads a real distance far away too.

Force modes:

- **Repel** (0): along the normal, out of the surface (the External shapes' push).
- **Attract** (1): toward the surface, holding at **Hover** metres outside it: `−normal × clamp((d − hover) / radius, −1, 1)`.
- **Flow** (2): along the surface: **Direction** projected onto the tangent plane, normalized.
- **None** (3): no force; read distance, normal and inside only.

## 2. Two sources

- **Shapes** (0): analytic primitives in the Field's local space, evaluated without a texture. Up to
  32, combined in order: the first shape starts the distance, each next one folds in by its operation.
- **Baked** (1): a distance grid from #110 (LFBK kind Sdf = 4, one channel, metres, cubic cells), baked from meshes or
  from the Shapes themselves in the editor or CLI, at most 64 cells a side.

Only the card knows the difference. Below it a grid is one of the shapes, and a baked Field is a list of one. A Point Set
is such a shape too, with a centre, a rotation and an operation ([shape-fields.md](shape-fields.md)).

Primitives (size meaning): Sphere (x = radius), Box (xyz = half size), Capsule (x = radius, y = half length
of the segment along local Y), Torus (x = major radius, y = minor radius, in the local XZ plane), Plane
(the local XZ plane, normal +Y; size unused), Grid (its own box; size unused). Each has a centre and a rotation (Euler degrees XYZ in the
editor, a quaternion in the package).

Operations: Union, Subtract (this shape cut out of the result), Intersect, and their smooth versions with a
blend radius `smooth` (metres; polynomial smooth min, `h = clamp(0.5 ± 0.5 (b − a) / k, 0, 1)`).

Outside a baked grid's box the distance is the grid's value at the clamped point plus the distance to the
box, so it stays continuous and grows correctly far away.

The Field's Offset places the local space in the effect; Draw Matrix and Owner Matrix move it with the effect
like every other World Field. Scale is assumed uniform: distances scale by the mean axis scale.

## 3. Package (format version stays 1 before RC)

`WorldFieldKind.Sdf = 9` (`world_field::Kind::Sdf`). Its v11 tail after `selfOnly`:

```
u8 forceMode (0..3), f64 hover
u32 count (1..32), per shape:
    u8 op (0 union, 1 subtract, 2 intersect, 3 smooth union, 4 smooth subtract, 5 smooth intersect),
    u8 primitive (0 sphere, 1 box, 2 capsule, 3 torus, 4 plane, 5 grid),
    f64 smooth, f64 centre xyz, f64 rotation quaternion xyzw (unit), f64 size xyz
    grid only: u32 length, LFBK Sdf (1 channel, cubic cells, <= 256 an axis, <= 262144 in all shapes)
```

Radius, Strength, Offset and Direction (Flow's direction, the v8 field) are the Field row's own.

## 4. GPU pack (WorldField shader module)

Field words: `1` step of the normal (float), `3` radius, `4` shape count, `5` data offset, `6` force mode, `7` hover,
`8..10` direction (world, unit), `11` distance scale (world metres per local metre), `17` time, `18` combine,
`19` strength. Data: world-to-local rows 0..2 (12 floats), then

- shapes: 16 floats each: op, primitive, smooth, where its grid starts in the data, centre xyz, 0, quaternion xyzw, size xyz, 0;
- grids, for all SDF Fields together straight behind the field rows (word 0 of the block: `world_field_pack::stillWords`, sent once):
  origin xyz, cell, dims xyz (as floats), 0, then one float per cell (x fastest).

The normal is the central difference of the local distance (step 1e-3 local metres; with a grid, half of
the smallest cell), taken to world by the transpose of the world-to-local rows and normalized; CPU and GPU use the same
steps, so they match.

## 5. Readers

The World Field (Scalar / Vec3) nodes already read Distance, Inside, Direction and Nearest. The SDF nodes
are named shortcuts and the motion helpers:

- `SDF Distance`, `SDF Normal`, `SDF Inside` — readers fixed to those results.
- `SDF Collide` — position pushed out to Radius outside the surface (particle radius), velocity's inward part
  reflected by Bounce and the tangential part slowed by Friction; same outputs as Scene Collide.
- Attract and Flow are Force modes of the Field itself (add its Force like any Field's).

## 6. Status

- [x] Binary (§3) and GPU pack (§4) decided.
- [x] Analytic primitive and operation numbering (§2, §3) decided.
- [x] Core CPU (LbWorldFieldSdf.cpp), package reader, GPU pack and WorldField.lsl.
- [x] Nodes SDF Field / SDF Shape, compiler (WorldFieldTable.Sdf.cs).
- [x] Bake from shapes or an OBJ mesh (SdfBaker, MeshDistance; the file is read by `ObjFile`, the reader of the Point File card, [point-files.md](point-files.md)): editor Bake, MCP `libera_field_bake`, CLI `bake --sdf`.
- [x] GPU Collide on an SDF Field (GpuSdfCollide lowers to World Field reads).
- [x] CPU and GPU Collide Field, the question `collide_field` in each engine, user docs.
- [x] A Point Set as a shape (#513, [shape-fields.md](shape-fields.md)).
- [ ] Samples.
