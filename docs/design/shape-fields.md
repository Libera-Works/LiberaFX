# A Point Set as a hit shape (#513)

Letters, a Procedural Model, a model file or a curve is a surface that particles hit, stick to or flow along, without a file in between.
Builds on the [SDF Field](sdf.md), [Point Sets](point-sets-attributes.md), [geometry plan](geometry-plan.md) and [collide shapes](collide-shapes.md).

## In short

```
Attribute Graph:  Text -> Fill -> Solidify -> Point Set 'Word'
Field Graph:      SDF Shape (Shape: Point Set, 'Word') -> SDF Field 'Word' -> Collide Field, Attract, Flow, World Field
```

- **One more shape, not one more Field.** *Point Set* is the sixth choice of **SDF Shape**, beside Sphere and Box. So Union, Subtract, Intersect and the smooth ones work with it: a word with a ball cut
  out of it, a model on a plane. Every node that reads an SDF Field reads it, on CPU and GPU, without a change.
- **The converter makes the distances once.** It asks Core for the points and triangles of the set, and writes a grid of distances into the package. Nothing is made when the effect loads or plays.
- **The grid moves with the card.** *Centre*, *Rotation* and the Field's *Offset* stay live, and the whole moves with its owner. Nothing is made again for that.
- **No setting is needed.** The cells are chosen for the shape.

## What is a surface

| The Point Set has | Distance |
| --- | --- |
| Triangles that close a body | negative inside. Bodies that overlap are one body: two letters that touch have no gap between them |
| Triangles that do not close (a flat letter, a tube without ends) | a shell of *Thickness* around the faces |
| Lines, or a curve | a tube of *Thickness* around the line |
| Points | a ball of *Thickness* around each |

Whether a body is closed is asked beside its faces: a ray and the one against it meet the same number of faces there, counted by side. Edges would say less, because two neighbours can be divided differently.
*Inside* is then decided as for the letters (#539): the faces turn round the place in sum. A model file whose triangles do not agree on their direction keeps the rule of before, an odd number of crossings.

*Thickness* is 0.05 m. A shell thinner than about two cells would fall between them, so it is never made thinner than that.

## The cells

| | |
| --- | --- |
| *Cells* = 0 (the start) | the finest cubic cells that need at most 32,768 in all. A word of 3 x 0.6 x 0.15 m gets cells of 2.6 cm; a cube gets 28 a side |
| *Cells* = 8 to 252 | that many along the longest side |
| Most | 256 along an axis, 262,144 in all shapes of one Field. That is the 64 x 64 x 64 of before, and a long thin shape can now use it along its length |
| Margin | 2 cells on each side. Farther out the distance is that of the nearest place of the grid plus the way to it: exact at the surface, up to about the size of the shape too long far away |

A detail smaller than a cell is lost. A wall thinner than a cell can let a particle through, and so can a particle that flies farther than the wall is thick in one step (as in [collide shapes](collide-shapes.md)).

## A shape that moves or changes

| | |
| --- | --- |
| Moves or turns as a whole | free: a wire to *Centre* or *Rotation*, or the owner |
| Parts that move, each as a whole (one letter after the other) | one SDF Shape for each part, each with its own Point Set and wires. At most 32 |
| Becomes another shape (Bend over time, a morph, a wired pin of a model) | **refused**, with the name of the set. Recommended for later, in this order: baked frames for a motion that is known; distances made on the GPU each frame for one that is not |
| Only known in the engine or while playing (Engine Model, a spline of the level, particles) | **refused**, with what to use instead: *Bake from mesh file*, a Curve Field, or a Particle Field |

Why not each frame: 32,768 cells against 1,000 triangles are about 7 million tests of boxes and triangles. That does not fit beside a game on the CPU.
Why not at load: an effect that starts must not wait, and the grid would be the same on every machine.

## Cost

| | |
| --- | --- |
| Package | 4 bytes a cell: 128 KB for a shape with the cells chosen for it, 1 MB at the most. The shape itself is not in the package when nothing draws it or is born on it |
| Load | the bytes are checked and read. Nothing is computed |
| A CPU read | 8 values for the distance, 48 more for the normal, as for the baked grid of before. Nothing for a Field that nothing reads |
| A GPU read | the same |
| To the GPU | once. The cells stand in the field data straight behind the rows of the Fields, a place that does not move, and with a key of their content. Only the rest goes to the GPU in every frame, about 200 bytes for a shape |
| An effect without this shape | nothing: no byte, no test |
| The converter | once for each shape, kept for the next conversion by its content |

| Engine | The cells that do not change |
| --- | --- |
| Godot, Unity | the buffer of a reader lives on, so the cells are sent when it is new, or when their place or key is another |
| Unreal | the buffer of a reader is new in every frame. One buffer for each content keeps the cells, shared by all effects that have it, and they are copied on the GPU |

The baked grids of before gain from it too. Open, to measure in a quiet window: the copy in memory on the CPU (the words of a frame are gathered with the cells, 128 KB), and Unreal's copy on the GPU.

## One kind of grid in Core

Until now an SDF Field was either a list of shapes or a baked grid, with two paths in the package, in Core and in the shader. A grid is a shape now (`SdfPrimitive::Grid`), and a Field with *Source: Baked* is a
list of one. The source byte is gone from the package, and word 1 of the GPU row says the step of the normal: half the smallest cell, or 1 mm without a grid.

| Place | What |
| --- | --- |
| `Converter/Cpu/PointSetDistances.cs` | finds the set, refuses what moves, asks Core for the mesh, keeps the result |
| `Editor/Services/Bake/MeshDistance.cs`, `SdfBaker.cs` | the distances: the ones of *Bake from mesh file* |
| `libera_point_set_table_read` | the points and primitives of one set of a table, without an effect |
| `LbWorldFieldSdf.cpp`, `WorldField.lsl` | the grid as a shape |

The plugins know one thing of it: `world_field_pack::stillWords`, the words that they send only once.

## Not in this part

- CPU Collide Field reads an SDF Field already, so the fifth wish of the issue is done.
- Moving shapes, as above. Thin shapes and fast particles: a test along the way of a step, for all Collide nodes together.
- The thickness of a curve by its knots (*Scale*).

## Tests

`Tests/WorldFieldTests.PointSets.cs` (`--world-fields`): a box model against the formula of a box; two boxes that overlap; an open sheet, a line and a set that reads another; the cells of a long shape; union with a ball; a wired *Centre*; what is refused, and with
which words; a particle that bounces; the same bytes twice. `WorldFieldSdfTests.cpp`: a grid as a shape, turned, moved and combined, the GPU words, and that the cells are not written again. `PointSetTests.cpp`: one set of a
table. One scene more in the question `collide_field`, for all engines: a particle on a crate.
