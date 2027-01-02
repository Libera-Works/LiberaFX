# Metaballs that are boxes, capsules and rings

Status: written (#489), not built or run yet. The page of the renderer itself is [metaball-renderer.md](metaball-renderer.md).

A Metaball Renderer fuses balls. With a shape it also fuses boxes, capsules and rings, with each other and with balls, in one surface.

## Where the shape is chosen

| What | Where | Meaning |
|---|---|---|
| Shape | parameter `shape` of the renderer card: Sphere, Box, Capsule or Ring | the shape of every particle of the card |
| Shape | optional Render Graph output `shape` (Float: 0 Sphere, 1 Box, 2 Capsule, 3 Ring) | each particle has its own; the nearest whole number counts |
| Size | Render Graph output `size` (FloatX3, metres) | the whole box around the shape, before it is turned |
| X, Y, Z Axis | Render Graph outputs `xAxis`, `yAxis`, `zAxis` | the directions of the shape, as on a Model Renderer. Their lengths scale Size |
| Melt Width | Render Graph output `melt` (Float, metres) | how far from its face a shape reaches for others |
| Radius | the output of today | of a Sphere only |

The output `shape` is necessary: shapes that melt into each other are particles of one renderer. A new card has Orient Axes (Render Particle Orientation) on
the three axes, as a model has. So the particle turns its shape with no more work.

Size says the whole box, because that is what one measures:

- Box: the three edges.
- Capsule: it stands along Y. Y is the whole length with both caps, X is the diameter. Y less than X is a ball of the diameter Y. Z is not read.
- Ring: it lies in the XZ plane. X is the outer diameter, Y is the thickness of the tube (at most a third of X, so that there is always a hole). Z is not read.

The numbers 0 to 3 and the distance functions are those of the shapes of an SDF Field ([sdf.md](sdf.md)).

**One rule at run time.** A card with Sphere and nothing on `shape` compiles as before: the four outputs position, radius, weight and color. In every other case
the compiler adds fourteen floats to the row, always in the order shape, size, melt, xAxis, yAxis, zAxis; the shape of the card is then a constant of the
Render Graph. Core finds the place of `shape` (slot 4) and refuses a row where the others do not follow it. Slot 4 is absent, or 0 in a work list, for balls.

## One field

A ball has the field `weight * q^3` with `q = 1 - d^2 / radius^2`. The surface is where the sum is the Iso Level. A ball alone with weight 1 shows its surface at
`core * radius`, with

    core = sqrt(1 - cbrt(isoLevel))      (0 when the Iso Level is 1 or more)

A shape has the same field of its signed distance D (0 on its face, negative inside):

    u = max(0, core + (1 - core) * D / melt)
    q = max(0, 1 - u^2)

- A shape alone with weight 1 shows exactly its own face, for each Iso Level below 1. Size is what one sees, not the reach.
- The field ends at D = melt. Two shapes start to pull at each other when their faces are less than two Melt Widths apart. They become one body when the gap is
  about half a Melt Width (0.56 of it between two flat faces at an Iso Level of 0.5).
- For a ball it is the formula of today: face at `core * radius`, melt `(1 - core) * radius`. So balls and shapes add up in the same way, and a Sphere between
  other shapes looks as it does alone. It uses Radius and the formula of today, not Size.
- Deep inside a shape the field is flat (`weight`). There is no surface there, so no normal is asked for.

Melt Width is at least one Voxel Size of the card. Less would put the whole slope of the field between two points of the grid, and the surface gets steps.

## One source

`Core/Shared/Shaders/GpuShared/Shapes.lsl` has the distance functions, one for each shape. Two things read it: World Fields on the GPU (SDF Field, where the
functions come from), and metaballs. `Core/Shared/Shaders/GpuMetaball/MetaballShape.lsl` makes the field, the reach and the checks of a metaball from it. The kernels
of the GPU import both. Core's mesher for the CPU compiles the same text as C++ (`LbMetaballShape.generated.inl`, as for the random rule and the fast
functions). So the CPU, the GPU and the three engines have one formula. A test refuses an old copy.

The SDF Field of the CPU keeps its templates: they work in double and on two points at once (#292).

## Bounds and normals

- The box of a turned shape is exact: a Box `sum of |axis| * half edge`, a Capsule `|yAxis| * half line + r`, a Ring `r + R * sqrt(1 - yAxis^2)` for each axis of the
  effect. Melt Width is added. The grid, the culling box and the loop of the kernel come from it.
- The CPU also leaves out a brick of the grid when the distance at its centre is more than Melt Width and the half diagonal of the brick.
- Normals stay central differences of the grid. They know nothing about balls. The edges of a box are as sharp as the grid is fine.

## What it costs

- Balls: nothing changes. The same row, the same kernels ReduceBounds and Splat, the same rows of eight points on the CPU. Shapes have two kernels of their own,
  ReduceShapeBounds and SplatShapes, which take the place of those two in the work list. The number of dispatches stays seven.
  An effect of balls does not compile the two of the shapes at its load, and the other way round (`effectPrograms` in Core says it to every engine).
- Shapes: fourteen floats more for each particle, and for each point a distance function instead of a sum of squares. The kernel visits the box around the turned
  shape, so a long thin capsule at 45 degrees visits many points that it does not reach.

A shape thinner than about two cells of the grid can get holes, as a small ball does today.

## Direct Draw

The Draw Matrix scales Radius and Melt Width by its longest column. The axes carry its scale for Size, as for a model.

## Not in this step

- Other shapes: ellipsoids, lumps, any mesh, cones. Each is one function in `Shapes.lsl` and one number.
- Shapes that take away from the surface (Subtract).
- Shapes that melt only with some others.
