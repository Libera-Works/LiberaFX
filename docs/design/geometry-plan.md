# Geometry plan

A geometry plan builds a mesh from a graph: shapes and modifiers as steps, branches, Merge, groups, and Copy to Points. It
is step G2, and the Core part of G3, of
[issue #192](https://github.com/Libera-Works/LiberaFX/issues/192). This page is for people who work on Core or on the
converter.

**State.** Every procedural model in a package is a geometry plan: each Shape, modifier, Merge and Copy to Points node that
reaches the result becomes one step, inputs first ([procedural-nodes.md](procedural-nodes.md) §6). Group, Keep and points
given from outside are in Core and in the packet, but no node writes them yet. Tests:
`liberafx_geometry_plan_tests`, `liberafx_geometry_plan_packet_tests`.

Files: `Core/include/liberafx/engine/Procedural/LbGeometryPlan.h`, `Core/Source/Procedural/` (`GeometryPlan*`), `Core/tests/GeometryPlan*`,
`Converter/Cpu/GeometryPlanWriter.cs`, `Tests/GeometryPlanWriterTests.cs`. Callers: `LbProceduralAdapter.h` (procedural
resources, the same code in every engine), `LbCpuParticlePointSets.cpp` (a model as a Point Set) and
`ProceduralMeshPreview.cs` (the editor's preview, through `libera_geometry_plan_*`).

## Steps

A plan is a list of steps. Their number has no limit of its own (#356): a step keeps about 2 KB, and the memory of a plan has a limit. An input of a step is the number of an earlier step. The last step is the result.

| Step | Inputs | What it does |
| --- | --- | --- |
| Shape | 0 | One of the 24 procedural shapes, with the same descriptor as a procedural model |
| Modifier | 1 | One of the 13 modifiers, with the same record as a procedural model, on the whole mesh or on one group |
| Merge | 1 to 8 | The inputs after one another. Nothing is welded between them. The pivot is the first input's |
| Group | 1 | Writes one group by a rule |
| Keep | 1 | Keeps the triangles of a group and the points they use. `invertGroup` keeps the other triangles |
| Sweep | 0 | A section moved along a line, circle or helix, or along a curve handed over from outside; or a profile turned round an axis ([Revolve](#revolve)) |
| Point Set | 0 | The triangles of a Point Set handed over from outside, for example an imported model, with all that they carry |
| Copy to Points | 2, or 1 | One copy of the first input at each point of the second input, or at each point handed over from outside |

A chain of one shape and its modifiers gives the same bits as the procedural model that the plan replaced
(`libera_procedural_model_create` and `_evaluate`): positions, normals, tangents, UVs, indices, bounds and pivot.
`GeometryPlanTests.cpp` keeps hashes of the old results for every shape with every modifier and for 400 random chains. The
arithmetic of the shapes and modifiers is in `Core/Source/Procedural/` (`ProceduralModel*`).

## Groups

A group is a column of 0 and 1 on the points or on the triangles. A plan has up to 16, by number; the converter gives each
name its number.

A rule tests each element:

| Test | An element passes when |
| --- | --- |
| Box | its position is inside the box (a triangle: its centre) |
| Normal | its normal is within an angle of a direction |
| Uv | its UV0 is inside a range (a triangle: its centre) |
| Every | it is one of `run` out of every `every` elements, from element `first` on |

The result replaces what the group holds, or is joined to it, cut with it or taken from it.

- **Seams stay closed.** A point that a UV seam or a hard edge splits has several vertices. They are in a group together.
- A modifier on a group of triangles moves the points those triangles use.
- A group is deformed over its own length. Twist on the upper half of a cylinder turns from one end of that half to the
  other.
- A new point in the middle of an edge (Subdivide) is in a group when both ends are. In a Merge, an input without the group
  is outside it.
- Modifiers that add points (Array, Subdivide, Solidify, Mirror beside the original) take no group. Keep the part, modify
  it, keep the rest, and Merge. This way there is one rule for what happens at the border of the group.

## Copy to Points

The points come from one of two places. The node picks: its input, or a Point Set by name
([procedural-nodes.md](procedural-nodes.md#the-first-geometry-graph-g1-with-merge-and-copy-to-points)).

| Points | What they are |
| --- | --- |
| A mesh (input 2) | Its places. Vertices that a UV seam or a hard edge splits are one point, so a box with one segment has 8. The normal of a place is the middle of the normals of its vertices |
| Given | Positions and normals that the caller hands over, for example from a Point Set. Without normals, all point along +Y |

Each copy is scaled, turned about its own X, Y and Z, stood up along the normal of its point, and put on the point. Then its
pivot is on the point.

- **Normal.** `align` turns +Y of the mesh the shortest way to the normal. A normal of length 0 counts as +Y. With `align`
  off, all copies stand upright.
- **Scale and rotation** lie between two ends. The seed and the number of the point decide where, and nothing else does. So a
  point keeps its numbers when points are added after it.
- The pivot of the result is the pivot of the points' mesh. With given points it is the pivot of the copied mesh.
- Groups of the copied mesh come along. Groups of the points do not.
- To copy to a part of a mesh, put a Keep before it.
- **Attributes.** Every vertex of a copy can have `Copy`, the number of its point from 0 on, and `CopyCenter`, the place of the
  point as the mesh was built. A later card that moves the copies does not change `CopyCenter`, as with `LetterCenter`. They
  take two user columns (`copyColumn`, `centerColumn`) and 16 bytes a vertex each, and only when something in the effect
  reads them. The attributes of the copied mesh come along, so a word that is copied keeps its `Letter`; of two Copy to Points
  after one another the last one gives the number. Points that move have no `CopyCenter`.

**The number of points is fixed when the plan is created.** For given points the step says it (`count`), and any other number
is refused (`Points`). Given points are of two kinds:

| `moving` | Handed to | Limits |
| --- | --- | --- |
| 0 | `Plan::create`. They belong to the plan like the steps: the same steps and points are the same plan | Fixed mesh |
| 1 | `Instance::evaluate`. They are copied and compared, so points that did not move cost no work. The first `evaluate` needs them; later ones may leave them out | Changing mesh |

**A number that is not known yet.** In a packet the `count` of points that do not move may be 0: nobody knows yet how many
points an engine mesh has. `read` and `predict` take such a step and count one point. `Plan::create` refuses it (`Points`); the
caller puts the number in first. `LbProceduralAdapter.h` does that when the Point Set has its points.

One evaluate of 64 copies of a 256-vertex leaf (16,384 vertices, all points moved) takes about 0.45 ms, and 0.0004 ms when no
point moved. An Array with the same number of copies takes about 0.5 ms. (Windows, Release, best of 600, on a machine that did
other work too.)

## Sweep

A step without an input: it makes a mesh from a path and a section ([the design](procedural-nodes.md#sweep-g4)).

- **The path** becomes knots of a curve set, 8 for each turn, and the frames of the rings come from the code of the spline Point
  Sets. The plan keeps that curve set, and its instances share it. With the path `Given` the caller
  hands over the curve set itself (`Points::curve`, by `slot`), for example a spline Point Set, and says in `closed` whether its ends meet. A
  missing set, a set without a curve or another `closed` is `Problem::Points`.
- **Several curves in the set** (#116, the outlines of a text): every curve gets a skin of its own with all Segments and Sides, as if it were
  alone, and they follow each other in one mesh. `strips` says how many curves there are and `closed` how many of them are closed;
  `describeCurves` finds both when the set is there. An empty curve makes nothing. `start`, `end`, the radius curve and the twist
  curve run along each curve. With `tile` a repeat is as long on every curve. A `moving` path follows the first curve.
- **Values for each curve** (#657): with `Step::varies` a set of curves that stays gives each of them its own row of radius, twist, start and end. Each curve is bit for bit
  the one that it is alone with these numbers. `SweepRule::columns`: the attributes of the curves go on to the vertices. `describeCurves` finds them with the set.
- **`moving`** (only with `Given`): `Instance::evaluate` takes the curve set too. Without one it keeps the last; before the first one it is
  `Problem::Points`. The plan does not keep or compare such a curve, so instances with different curves share it. `closed` stays as it was built.
- **The rings** are Segments + 1, at equal distances over the part from `start` to `end`, if the path has no corners. The radius and the twist of a ring are the number of the
  step times its curve at that place of the whole path: 65 samples with straight lines between them.
- **Corners** (#429). Where the curve set turns by more than 15 degrees at once in a knot, a ring stands in the knot, so that the skin is as
  thick there as beside it.
  - `corners` says how many there are between the ends of all curves; `describeCurves` finds it. Each adds one ring, so a curve has Segments + 1 +
    its corners. Between two corners the rings stand at equal distances, and a longer part has more of them. A path without corners is bit
    for bit what it was. A curve that closes in a corner has that ring as its first and its last one.
  - The ring lies halfway between the two directions, where the skins of both sides meet. Across the corner it is wider by 1 / cos of half the
    angle, at most 2 (half the angle 60 degrees); a sharper corner keeps the section of the limit.
  - `start` and `end` that rest: the rings stand between them, and the room of a corner outside goes to the other parts. With bit 1 of
    `animated`: the rings stand on the whole path and `start` and `end` cut them, so a corner stays where it is while the skin grows. A
    corner that is cut off has no ring.
  - A `moving` path keeps the rings of the corners that its first pose had, also while a knot is straight. With another number of knots they are
    found again, as many as there is room for. A Point Set of an effect from a pool is made again for each new life, which has
    a first pose of its own.
  - **V follows the length**, not the number of the ring. When rings move along the path (bit 1 or `moving`, with corners), `Mesh::rings` keeps
    for each vertex the number of its ring, with a fraction for a point between two rings, and the last step reads V from a table.
  - Known limit: a ring that is closer to a corner than the skin is wide reaches over it on the inside of the bend.
- **`animated`** says what a connected input changes: bit 0 the radius and the twist, bit 1 `start` and `end`. Its block is `radius, twist,
  start, end`. An `end` that is not larger than `start` draws nothing: all points are at one place.
- **The ends meet** when the path is a circle, all of it is drawn, bit 1 is off, the radius curve has equal ends and the twist is a whole
  number of sides (a strip or an open section: whole turns). Then the last ring has the vertices of the first one, and no caps. With bit 0
  on, the twist curve must also have equal ends, because the twist can become any number. Only the numbers of the step decide it, so
  the index list never changes.
- **The pivot** is the origin of the path's coordinates.
- **`tile`**: V runs from 0 to 1 in the steps, and every vertex keeps the step of its Sweep. The last step multiplies V by the length
  that is drawn, divided by `tileLength`. So V follows a length that changes, and a group by UV sees 0 to 1.

### Revolve

The sections `Revolve` and `RevolveInside` (#192) take the path as a profile that turns round +Y. It is no step of its own, because everything along the
path is the same: rings, curves, `start` and `end`, tiles, corners, several curves, a moving spline, and the limits.

- **A point of the profile** is (d, y, 0) for `Line`, with d = radius times its curve; (r, d, 0) for `Flat`, with r from `pathRadius[0]` to `pathRadius[1]`;
  and (x d, y, z d) for the curve point of `Given`. Only `Flat` takes a negative d. `Circle` and `Helix` are refused. The angle is `sweepDegrees` times x / `sides`, and the twist.
- **Poles.** A ring on the axis (closer than 0.00001) is one place with one normal, and the place numbers have no gaps. Only when that cannot change:
  not with bit 1 of `animated`, not for a `moving` curve. `Counts::places` counts such a ring in full, as an upper bound.
- **Side.** The outside of a profile that goes up; the upper side of `Flat`, whichever radius is larger. `RevolveInside` is the other side.
- **Caps** lie between the axis and the first and last ring. `Flat` has none. An `end` that is not larger than `start` puts all points on the axis.
- At a corner of the profile the ring keeps its size: there is no mitre. The normal there is the one between both sides.

## Even shapes

Even Sphere and Even Hemisphere (#479, `ProceduralModelEvenSphere.cpp`) are for points: the rings of Sphere crowd at the poles.

- An icosahedron with a corner on top; every edge is cut into Segments U parts along the great circle. The longest edge is less than
  1.24 times the shortest one, for every number of segments (`GeometryPlanEvenSphereTests.cpp`).
- **One vertex for each place:** 10 n² + 2 for the sphere, 5 n² + 5 n / 2 + 1 for the half (n is even there, so that a ring lies on the
  equator). A particle for each vertex is therefore a particle for each place. Only a cap has its own copies of the rim.
- **UV** is the shape seen from above, the angle from the pole as the distance from (.5, .5). So there is no seam, which would need a second
  vertex at one place. Sphere stays the choice for a texture that goes around.

## Point Set

A step without an input (#192): it takes a whole Point Set with its triangles (`Points::mesh`, by `slot`), as an engine gives an
imported model. `describeMesh` fills in how much it has, so that a plan is predicted before
anything is built.

- **What it carries:** positions, triangles, normals, UV0, UV1, colour, the named columns, and for each triangle the number of its
  material slot. UV1 and colour are in the vertices of the view; `Instance::userColumn` and `Instance::sections` give the others. A
  copy and a new point in the middle of an edge get them too. A Shape beside it is white, with UV1 like UV0, in slot 0.
- **Smooth normals:** a point adds the unit normal of each of its triangles times the angle the triangle has there (#495).
  The size of a triangle and the diagonal of a flat square do not count. A triangle that is a line adds nothing.
- **Normals:** those of the import stay while no step moves a point (Merge, Group, Keep and Subdivide do not). After a
  step that does, they are made from the triangles, and an edge that was hard in the import stays hard: vertices at the same place
  share a normal only when their imported normals were the same. Tangents are always made from UV0.
- **Seams:** vertices at the same place move together, so no step opens a seam.
- **The pivot** is the origin of the set's coordinates.
- **Refused:** a set that a skeleton or morphs move, a spline, lines, and points without triangles (`Problem::Points`). The limits
  are those of every plan.
- **Drawn** with one material. The slot numbers are kept for later.
- **Fill** (#651): the mesh can also be the surface inside the lines of the set (`MeshRule::fill`; [design](fill.md)). `fillCurves`
  makes it, `describeMesh` counts it, and the rest is the same step. Parts of a curve set, as letters, are filled one by one and give their attributes as named columns.

**A Point Set from such a plan.** A Procedural Model of the Attribute Graph can read other sets of its scope. The table has it as
kind 15: how many sets, its own name, the index and the name of the set of each slot, then the packet. The runtime orders these sets, refuses a circle, and builds
one again when a set that it reads is replaced: a mesh that arrives after the start, or is imported again. When the model cannot be built (too many
vertices, for example), its set is empty, and the engine's log says once for each effect asset which set and why
(`SpawnableHost::nextPointSetMessage`). A model that is drawn
reads its sets once.

**Which side is outside.** The faces of a set point along (b - a) x (c - a), in the coordinates of the effect, as those of every
plan. Unity's and Godot's meshes have that order when they arrive. Unreal's are the other way round, so its
component turns each triangle when it hands the mesh over (`PublishPointSetMesh`).

## The packet

A package carries the steps as an LFGP packet: 32-bit little-endian words, at most 12 KB. A chain with 16 modifiers takes
2 KB.

| Part | Words |
| --- | --- |
| Header | magic `LFGP`, version 1, number of steps, size in bytes |
| Every step | operation, number of inputs, the inputs, group (-1: none), invert |
| + Shape | the 20 words of `LiberaProceduralModelDescriptor` |
| + Modifier | the 24 words of `LiberaProceduralModelModifier` |
| + Group | the 18 words of `GroupRule` |
| + Sweep | the 150 words of `SweepRule`. A curve from outside is not in the packet, and `closed` is 0 there. `strips` is not in it: the runtime finds it with the set |
| + Point Set | the 12 words of `MeshRule`: the slot, then six zeros, because its counts are known when the set is there. Then five words that are 0 but for a [Fill](fill.md): a bit for each slot with lines (the slot before is 0), every inner line, flip, precision, distance |
| + Copy to Points | the 17 words of `CopyRule`; the last two are -1 when nothing reads the attributes. Given points are not in the packet |

The order of the fields is in two places: `GeometryPlanWriter.cs` writes it and `GeometryPlanPacket.cpp` reads it. The
generator for the GPU particle record (#291) cannot hold it, because that one describes fixed rows of 16 bytes and a
packet has parts of different length. So `GeometryPlanPacketFixture.h` is one packet with another value in every field.
The writer's test must write exactly that packet, and the reader's test must read the same steps from it.

`readPacket` treats a packet as untrusted. It reads and checks everything once without taking memory: the size, the number
of steps, the inputs, the groups, and every number. Then it fills the list of steps and predicts the plan.

A `ProceduralModel` in the render configuration has the packet as its `definition`. Its `inputs` are only the connected
ones. Each names the `step` it belongs to (a modifier marked as animated) and the `block` of four numbers it writes. The
Point Set table has the packet after a length.

Values of a modifier that come from attributes ([values from attributes](values-from-attributes.md)) follow the packet in the
`definition` of a model: the words magic `LFGV`, version 1, number of blocks from outside and number of rules, then for each
rule its step, its bytes and the rule (LFPA). Input rows after the last step give the blocks from outside. A Point Set has no rules.

**A package from before this packet** holds its models as `PFX1` with kind 0. Core does not read them: reading the package
gives `UnsupportedBinary`, and for a drawn model the message "this procedural model is from an older converter: export the
effect again". `PFX1` stays the format of procedural textures and materials.

## What runs when

A step is **changing** when its own numbers are marked as animated, when time moves it (Twist, Wave and Noise with a speed), or
when it reads something that changes. Everything else is
built once, when the plan is created, and instances share it. A plan with the same steps as one in use is that plan. An
instance of a plan without changing steps keeps no copy of the steps.

- `Instance::evaluate` works out the steps whose numbers changed, and those that read what they change. A Bend that moved
  does not run the branch beside it.
- A step reads only what it needs. A group by UV does not follow a Bend; a group by box does.
- Columns are shared. A step that does not write a column points at the column of the step before it. The index list,
  welds and UVs never change while playing, so an instance does not copy them.
- **Values and shape count apart.** `vertexRevision` grows when points move. `indexRevision` grows when triangles turn
  round, which happens when a scale changes its sign.
- All memory is taken when the instance is created. `evaluate` takes none, not even the first time.
- When a step fails (a point is not finite), the view keeps the last good mesh. The next `evaluate` works out every
  changing step again.

Each changing step keeps its own result. This costs 12 bytes a point for each changing step, and it is what makes it
possible to run only the steps after the one that changed.

The number of points of a step is fixed when the plan is created. A Keep on a group that changes while playing is refused
(`ChangingPointCount`).

## What an engine does with a moving model

An engine keeps the vertex and index buffers of a model and writes into them what has changed. It never makes a new mesh for a
model that moves, because the number of points is fixed. A mesh is made when an effect starts, or when the Point
Set of the model has its first points.

- `procedural_adapter::ModelWriter` (`LbModelBuffers.h`) says what changed (`changed`: size, vertices, triangles) and writes the
  finished vertices of a host: its axes and units, moved by minus the pivot, with the winding the host shows. It also gives the box
  of the vertices that a triangle uses. Unreal uses it. Unity and Godot already keep their buffers and have the same steps in
  their own code; they can take this one.
- **Unreal** draws a model as a static mesh. `FLiberaProceduralMesh` writes the new vertices into the buffers of that mesh on the
  render thread. The primitives that draw it stay as they are and take the new box with their next update
  (`FollowMesh`). A model that no renderer shows costs no write.
- **Ray tracing** in Unreal: the model is in the engine's ray tracing scene, as any static mesh is. Its geometry is built again in
  each frame with new vertices, in the same memory. So the engine must not make that geometry smaller after its first build:
  `KeepRayTracingSize` switches this off for models that move.
- Models cast no shadow and have no motion of their single vertices in the motion vectors. Both were so before.
- **The editor pays more than a game.** Until 2026-12-26 each new mesh was also stored as the source of an asset, which only the editor
  does. So a time that was measured in the editor says too much about a game.

Measured (#394, 2026-12-26, Unreal 5.9 in the editor's program, 60 effects of a fight, game thread, median of 200 frames, one run
each on a PC with other work): 91 ms with a new mesh in each frame, 7.6 ms with kept buffers. The same scene without effects takes
1 to 2 ms. The picture is the same to the pixel (`Libera.Runtime.ProceduralMeshMoves`).

## Limits

| What | Limit |
| --- | --- |
| Inputs of a Merge, groups, sets of given points | 8, 16, 8 |
| Mesh that stays fixed | 65,536 vertices, 131,072 triangles |
| Mesh that changes while playing | 16,384 vertices, 32,768 triangles |
| Memory of a plan with one instance | 32 MiB. It is the limit of the number of steps too: about 85 that change 16,384 vertices each, or some thousands of small ones |

The limits hold for every step, not only for the result. `predict` gives upper bounds without building anything, and
`Failure` names the step and the reason.

## What comes next

The nodes that write Group and Keep, and callers that hand over points that move.

UV1 and colour have no column yet, because no step writes them: UV1 repeats UV0 and the colour is white, as in every shape.
