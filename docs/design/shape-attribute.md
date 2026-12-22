# Every shape is an Attribute (#192)

Status: study, 2026-12-22. Nothing here is built. It answers the user's idea on [#192](https://github.com/Libera-Works/LiberaFX/issues/192): every shape (emitter shapes, Procedural Models, imported models, splines) is output as Attribute, transformed there, and only then goes to an emitter, a drawn model, a Field or a Topology.

Builds on [Point Sets](point-sets-attributes.md), the [geometry plan](geometry-plan.md), [procedural nodes](procedural-nodes.md) and [splines](spline-point-sets.md). Section 9 says what was measured and what is only supposed.

## In short

- **Do it, by extending the Point Set. No new kind of data.** A Point Set already holds points, triangles, lines, curves and named columns. The geometry plan already makes one from a graph. What is missing are the connections between them.
- **A shape is a function where it can be, and a table only where it must be.** A function takes random numbers and gives a point with its values. Bend, Twist, Noise and six more modifiers already work on one point alone, so sphere -> bend -> noise -> emitter needs no table of points and never repeats. Only readers that need a finite set (Topology, Field, drawing) make a table.
- **An imported model goes the same way:** Engine Model -> Attribute -> bend -> drawn, emitter, Field, Topology. It starts as a table, but the steps after it can still be functions.
- **The price:** the arithmetic of shapes and modifiers must exist once for CPU and GPU. Today it is C++ only. That is the largest and riskiest step, and [#379](https://github.com/Libera-Works/LiberaFX/issues/379) (moving the vertices of a drawn model) needs the same one.

## 1. What exists today

### Emitter shapes

| Shape | CPU | GPU | Where the points are |
| --- | --- | --- | --- |
| Sphere | operation 0x43 | lowered by the converter to 20 instructions | **inside** the ball, even by volume (cube root) |
| Box | operation 0x42 | 15 instructions | **inside** the box |
| Circle | operation 0x44 | 9 instructions | **on the line** of a circle in the XY plane |

- CPU: `Core/Source/Particles/LbCpuParticleNodes.cpp:962`. GPU: `Converter/Gpu/GpuEmitterShapeLowering.cs`. These are **two hand-written copies** of the same formulas.
- No memory, no table, endless different points. The random numbers come from the particle's seed, so CPU and GPU agree.
- A CPU emitter shape is a node in Spawn. A GPU one is a setting of the Spawn step (`GpuSpawnShapeKind`, `Converter/Gpu/Model.cs:17`).
- Every other emitter shape is a Point Set, read with Point Set Sample.

### Procedural Model

- A graph of geometry nodes becomes a plan of at most 64 steps (`Core/include/liberafx/engine/Procedural/LbGeometryPlan.h`): 24 shapes, 13 modifiers, Merge, Copy to Points, Sweep. Group and Keep are in Core without nodes.
- While it runs, only **positions** are a column. UVs are fixed. **There is no UV1 and no colour**: UV1 repeats UV0 and the colour is white (`Core/Source/Procedural/GeometryPlanInternal.h:51`). Normals and tangents are made again from the triangles at the end.
- The result is a vertex list (72 bytes a vertex) and triangles. It has one material.

### Point Set

`Core/include/liberafx/engine/PointSets/LbPointSet.h`:

- Domains `Point` and `Primitive` (line 17). A primitive is a triangle, a line, or a segment of a curve. **There is no edge domain.**
- Columns: Position, Normal, Tangent, UV0, UV1, Color, and up to 16 named ones of 4 floats a point. Also sections (material slots by name), skin, morphs, weights and strips.
- Sources: Procedural Model, Engine Mesh, Skeletal Mesh, Procedural Spline, Engine Spline, External Points, shared points, particles, events, topology, frozen points.

### Conversions

| From -> to | Today |
| --- | --- |
| Procedural Model -> Point Set | yes, but not with wired pins, and not when it reads a Point Set itself (`Converter/Cpu/PointSetTable.cs:506`) |
| Engine Mesh -> Point Set | yes, with triangles, UV0, UV1, colour and sections |
| Point Set -> emitter | yes: a random place on the surface, a random point, a point by number, along a curve. **Never inside** |
| Point Set -> Field | yes, as points with a colour |
| Point Set -> Topology | **position and colour only** (`Core/Source/Particles/LbCpuParticles.cpp:233`). Normals, UVs, named columns and triangles are not read |
| Topology -> Point Set | lines. The normal is always +Y; UV0 is the place along the strip, UV1 the width |
| Point Set -> Procedural Model | **places and normals only**, for Copy to Points, or a curve for Sweep (`LbProceduralAdapter.h:311`). The triangles do not come along |
| Point Set -> drawn model | **missing** |
| Emitter shape -> anything else | **missing** |

So an artist who bends a shape, draws it and emits from it builds the model twice: once in the Effect Graph and once in the Attribute Graph.

### What the bundled samples use

105 samples. 82 CPU emitter shape nodes: 53 give a position, **20 are only a random direction for a velocity**, 9 are not wired to anything. Two have a wired radius. Five GPU programs use a shape. 35 samples have a Point Set and 30 a Procedural Model.

## 2. The model

**One shape value is a Point Set.** The name stays.

| A shape carries | Held in | Change |
| --- | --- | --- |
| Points; faces, lines, curve segments | `Point` and `Primitive` domains | none |
| Values | the six built-in columns and the named ones | the geometry plan learns to carry them |
| Material slots | sections | the geometry plan learns to carry them |
| Edges | **not stored** | worked out from the triangles when a Topology asks (section 7, step 5) |
| How it was made | the plan's steps | new: a reader may ask the steps instead of the table |

Why not something new: a second mesh format would need copies at every border and its own GPU layout, viewer, bake and freeze. That was already refused in [procedural nodes](procedural-nodes.md) §7.

| Today | In the model |
| --- | --- |
| Emitter Sphere, Box, Circle | a Shape step, read with **Pick: Inside** (Sphere, Box) or **Edge** (Circle) |
| Procedural Model | a plan whose result is a Point Set. Drawing is one of its readers |
| Engine Model | a source with triangles, usable as the first step of a plan |
| Topology | a transform from points to lines; its result is a Point Set, as today |

**Domains stay independent.** Attribute makes and moves shapes. Topology only joins points. Emission only picks places. Drawing only draws. None of them learns how a shape was made.

### The route of an imported model

`Engine Model -> Attribute -> transform -> Procedural Model / emitter / Field / Topology`. The rule of #380 fits: a drawn Engine Model stays the engine's own, and it is never plugged **directly** into a Procedural Model. Through Attribute it may go anywhere.

| Value | In the Point Set today | In a plan | Needed |
| --- | --- | --- | --- |
| Points, triangles | yes | places only | a first step that takes the whole set |
| Normals | yes | made again from triangles | keep the imported ones while no step moves a point; after that make them again, keeping hard edges where the import split the vertices |
| UV0 | yes | yes | take the imported one |
| UV1, colour, named columns | yes | no | columns that Merge, Array, Subdivide and Copy to Points copy or blend |
| Material slots | yes, by name | no | a slot number a triangle. Drawing with several materials comes later; first all slots get one |

**Read once.** The mesh is read when Play starts. The plan is built at the first update that has it, and the model draws nothing until then. That is the way Copy to Points works today. A mesh that is swapped later is not followed. Pins of the steps (the angle of a Bend) still move.

| Engine | Where the mesh comes from | When it cannot be read |
| --- | --- | --- |
| Unreal | in the editor the imported mesh of LOD 0, baked into the component. In a cooked game the bake, or LOD 0 with *Allow CPU Access* | an error that names the binding and the bake; the effect does not start |
| Unity | the mesh, if *Read/Write* is on or in the editor; otherwise a bake on the binding asset. Triangle submeshes only | an error that names both ways |
| Godot | the mesh given with `set_mesh_binding`, triangle surfaces only | without a binding: an error, and the effect does not start |

| Size limit | Value |
| --- | --- |
| Read as a Point Set | 1,000,000 points, 2,000,000 triangles (`LbPointSet.cpp:14`) |
| Drawn after a plan, standing still | 65,536 vertices, 131,072 triangles |
| Drawn after a plan, changing while playing | 16,384 vertices, 32,768 triangles |
| Shown in the editor | 16,384 of each; a larger mesh is thinned |
| Bake | 72 bytes a vertex and 12 a triangle: 10,000 vertices with 20,000 triangles are 0.96 MB |

| Lost | What to do |
| --- | --- |
| **Skinning** | an emitter still follows a skinned mesh. **A drawn result cannot**: a plan refuses a skinned set, because moving meshes are GPU-only |
| **LODs** | only LOD 0 is read. A drawn result has one level. Use the engine's model when LODs matter |
| **Material slots** | one material at first |
| Sharing | a model that reads a Point Set belongs to one effect instance. 60 instances have 60 copies, unless the plan learns to share by mesh |

**To check first:** `setPointSetMesh` converts positions, normals and tangents to effect space, but hands the triangle order over unchanged (`LbCpuParticleHostPointSets.cpp:117`). For points this does not matter. For drawing, a mirrored basis could turn the faces inside out.

To bend one imported model **differently for each particle**, this route is wrong: that is vertex movement in the material (#379).

## 3. Function or table

### The rule

A shape is a **head** and a **tail**. The head gives a place from random numbers: a formula, or a pick in a table. The tail is a list of steps that each move one point without looking at others.

1. **A reader that only picks places** (an emitter) uses the function: head, then tail.
2. **A reader that needs a finite set** (Topology, Field, drawing, Copy to Points) gets the table: the plan runs over a mesh, as today.
3. **A step that looks at neighbours or needs the triangles** ends the function. It and everything before it become a table, which is the new head.
4. An imported model is a table from the start. A Bend after it is still a tail, so a **skinned** mesh can be bent and emitted from, on the GPU, without a second mesh.

The converter decides this at export. The author sees one line and chooses nothing.

**Adding a reader never changes another one.** If the shape is also drawn, the emitter keeps the function. Otherwise adding a drawn model would move every particle. The price: particles are born on the smooth sphere and not on the drawn facets. With 32 segments the difference is at most 0.5 % of the radius around the sphere, and 1.9 % along it with the default 8.

### Are the modifiers written for one point?

Yes, most of them, but in C++ only. `deformPoint` (`Core/Source/Procedural/ProceduralModelEvaluation.cpp:84`) takes one point, its U, the box of the input, the pivot and the time. `basePosition` (`ProceduralModelShapes.cpp:147`) gives the point of each of the 24 shapes from (u, v).

| Step | As a function |
| --- | --- |
| Transform, Twist, Bend, Taper, Wave, Swirl, Noise, Round, Mirror | as it is: one point in, one point out |
| Array, Mirror that keeps the original | one more random number picks the copy; `copyTransform` already gives its matrix |
| Merge | a random number picks the input by its area |
| Subdivide | nothing to do: it only adds points on the same faces |
| Inflate | possible with the function's own normal, but it differs from the mesh at hard edges. Table at first |
| Solidify, Keep, Group, smoothing, Topology | table |
| Point Attributes (colour, named columns) | already a program for one point (`LbPointRule.cpp`); it can run on the picked point |

Two things need care:

- **The box of the input.** Twist, Bend, Taper, Swirl and Round measure it. It is six numbers a step. Core gets them by running the plan once on a mesh, so both ways use the same box. If an earlier step moves while playing, the box moves too: a table at first.
- **Two copies of the arithmetic.** Writing the modifiers again as converter lowerings (as the emitter shapes are now) would break the rule of one implementation. So `basePosition` and `deformPoint` move to portable shader source, and Core's C++ is made from it, as the GPU reference already is (`Core/Source/Gpu/GpuReference.cmake`). The engine SDK ships without that source, so the generated file is committed. The hashes in `GeometryPlanTests.cpp` must not change. The hand copies of the emitter shapes go away.

### Normals

Today no modifier turns a normal. The plan makes smooth normals from the triangles at the end. A function has no triangles, so it moves two close neighbours of the point through the same steps and takes the cross product. **That is three runs instead of one, and only when somebody reads the normal.** At a pole or a sharp tip it falls back to the head's normal. The function's normals are the true ones of the smooth surface; those of a mesh are averages. They differ slightly.

### Even density

Uniform (u, v) is not even on the surface, and stretching or bending makes it worse. The table picks triangles by area, so it is even. A function needs a **map of areas**: a small grid of running areas over (u, v). The pick finds a cell, then a free place inside it, so the points stay endless.

Share of the particles that are in the wrong place (measured, 0 % is even):

| Shape | no map | 16 x 16 (1 KB) | 32 x 32 (4 KB) | 64 x 64 (16 KB) |
| --- | --- | --- | --- | --- |
| Sphere by plain (u, v) | 21.1 % | 2.5 % | 1.2 % | 0.6 % |
| Even sphere, stretched 4 times | 10.0 % | 1.8 % | 0.8 % | 0.4 % |
| Even sphere, bent 90 degrees | 14.3 % | 2.0 % | 1.0 % | 0.5 % |
| Even sphere, bent, then noise (3 octaves) | 22.3 % | 13.7 % | 10.2 % | 6.1 % |

- **Proposal:** no map for a bare Sphere, Box or Circle and for moves, turns and equal scales. Otherwise one map of 32 x 32, shared by all instances. Fine noise stays uneven by about a tenth, which I expect nobody sees.
- **Inside** stays even after Transform, Twist, Swirl and Mirror, because they keep volume ratios. After Bend, Taper, Noise and Round it does not. The first version accepts that and the docs say it. Inside needs a formula for the volume (Sphere, Box, Cylinder, Cone, Capsule...); for an imported model or an open shape it is refused, with a message.
- **A table with a tail** has the same problem. Its running areas are then measured after the tail, once, over the points it has already.
- **A shape that moves** would need its map again each frame. First version: the map of time 0.

### What it costs

CPU, one birth, one thread (section 9 says how it was measured). The VM around it is not included, in any row.

| | ns a particle |
| --- | --- |
| Sphere formula of today | 68 |
| Table: pick and read a position, 256 / 1,024 / 16,384 triangles | 56 / 62 / 83 |
| A shape from (u, v): Box / Disk / Sphere / Torus / Coil / Knot | 7 / 19 / 35 / 35 / 101 / 146 |
| + Mirror, Taper, Round | 7 to 9 each |
| + Bend, Twist, Swirl, Wave | 17 to 27 each |
| + Transform | 46 |
| + Noise, 1 octave / 3 octaves | 118 / 272 |

So sphere -> bend -> noise (3 octaves) is about 360 ns, and about 1.1 µs with a normal. For 1,000 births in a frame that is 0.36 ms and 1.1 ms. **A table is not slower on the CPU.** It costs memory and facets, not time:

- **A shape that stands still** with thousands of births a frame through Noise is cheaper as a table on the CPU.
- **A shape that moves** is cheaper as a function until the births in a frame reach about the number of its vertices, because the table is made and uploaded again each frame.

GPU, the Spawn kernel (the converter of `batch/14`):

| Spawn | Instructions | Packet | Memory read beside it |
| --- | --- | --- | --- |
| Point | 6 | 304 bytes | none |
| Circle / Box / Sphere, today | 15 / 21 / 26 | 608 / 800 / 976 bytes | none |
| Table, position only | 9 | 416 bytes | the table, with a binary search |
| Table, position and normal | 10 | 432 bytes | the same |
| Twist / Bend written as instructions | 13 / 14 more | 416 / 464 bytes more | none |
| Proposed: one "Shape" operation | about 8, for any chain | 80 bytes for the shape and 96 a step, estimated | the map, if there is one |

One operation that loops over the steps keeps one source and short packets, but it makes the interpreter shader of **all** effects larger. A large body inside that loop has cost minutes of shader building before (#195). It must be tried first, in all three engines.

### Bundled effects, before and after

"Table" is a sphere with the default 32 x 8 segments (297 vertices, 512 triangles): 31.6 KB on the CPU and 29.7 KB in the GPU block.

| Effect | Shapes that give a position | Today | All tables | With the rule |
| --- | --- | --- | --- | --- |
| FieldNoiseSphere (CPU) | 1 sphere | 0 KB | 32 KB | 0 KB |
| ReferenceFire (CPU) | 3 circles | 0 KB | up to 95 KB | 0 KB |
| ReferenceExplosion (CPU) | 4 spheres | 0 KB | up to 126 KB | 0 KB |
| GpuCurl100k (GPU) | 1 sphere | 26 instructions, 0 KB | 9 instructions, 32 KB + 30 KB | **26 instructions, 0 KB** |
| CpuMeshSurface (CPU) | a model as a Point Set | its table | the same | 0 KB if only the emitter reads it |

- **"All tables" would also change the look**: a Sphere is filled today and a table is a skin.
- In Unity the whole Point Set block is uploaded **again each frame for each GPU system** (`LiberaFxRenderScope.cs`, `SetWorldFieldData`), and one GPU reader brings along every set of its scope. 60 instances of GpuCurl100k would send 1.8 MB a frame for a sphere. The other engines were not read.
- With the rule **no bundled effect gets heavier**, because a bare shape stays the formula of today.

### How the author sees it

Every shape card has one line under its name:

- `Formula · no points stored` or `Formula · density map 4 KB`
- `Points · 297 points · 512 triangles · 32 KB` and, when a GPU particle reads it, `+ 30 KB for each GPU system, each frame`
- and **why**, with a link: `because Topology 'Lightning' joins its points`, `because Solidify needs the faces`, `imported model`.

The card already shows points and triangles for a Point Set (`Editor/Services/PointSets/PointSetCardStats.cs`). A shape with both kinds of reader shows both lines. An advanced setting **Store as points** forces the table, for the CPU case above or when the particles must sit exactly on the drawn facets.

## 4. CPU, GPU, Direct Draw

- **Function:** CPU particles in Core, GPU particles in the kernel. **Table:** CPU and GPU particles, Field, Topology, Constraint and drawing (also Direct Draw), all as today.
- **Same result:** CPU and GPU agree within float rounding, as the emitter shapes do now.
- **Moves while playing:** a function reads the pins at the birth of each particle, so an animated Bend costs nothing extra. A table that moves keeps today's limits and is made on the CPU. One heavy case: a 200 x 70 cylinder with five modifiers takes 3.2 ms a frame (#192).
- **Moving meshes stay GPU-only.** A skinned head is skinned at the picked place, on CPU and GPU, then the tail runs. Areas are those of the rest pose, as today.
- **Points made by the GPU** (GPU particles, GPU topology) can have a tail for a GPU emitter. They cannot start a drawn model.
- **An empty or missing shape** does what a Point Set does today: nothing is drawn or joined. The converter refuses an unknown name.
- **Order in a frame** does not change: sources, then particles, Constraint, Topology, drawing. A shape that reads a later stage sees the previous frame.

## 5. Graphs and editor

**A shape lives in the Attribute Graph** and has a name, as a Point Set has today. The steps are the **geometry nodes that exist**, inside the Procedural Model card, as Stack or Nodes. No second set of transform cards.

Only two things are new for the author:

- A geometry node **Point Set** ("this shape starts from..."): an Engine Model, a spline or another shape, with everything it carries.
- **Model** pins and Direct Draw take a shape **by name**. An emitter's shape choice lists the same names, and offers Sphere, Box and Circle directly. Choosing one of these makes the shape card, so a simple emitter stays one click.

**1. A sphere emitter**

```
before   Spawn:  Emitter Sphere (radius 1) -> Position
after    Attribute:  [Ball: Sphere, radius 1 · Formula]
         Spawn:      Emit from 'Ball' (Inside) -> Position, Normal
```

**2. An imported model, bent, drawn and used as emitter**

```
before   not possible (the model can be an emitter, but not bent, and the bent one cannot be drawn)
after    Attribute:  [Engine Model 'Statue'] -> [Bend 40°] -> 'Bent statue'
         Direct Draw:  Model = 'Bent statue'      (table, 8,000 points, read once)
         Spawn:        Emit from 'Bent statue' (Surface)   (picks in the mesh, then Bend)
```

**3. Lightning along the points of a model**

```
before   Attribute: [Engine Model] -> 'Statue'    Topology: Source 'Statue' -> Spatial -> ◆ Arcs    Ribbon: ◆ Arcs
         The arcs follow distances, so they jump through the air between an arm and the body.
after    Attribute: [Engine Model] -> [Noise, moving] -> 'Statue'
         Topology:  Source 'Statue' -> Mesh Edges -> ◆ Arcs    Ribbon: ◆ Arcs
         The arcs run along the surface, and tremble. Needs step 5, and a mesh of at most 16,384 vertices because it moves.
```

## 6. What it gives, and what it costs

**New:** an imported model that is bent, repeated, merged and drawn; one shape both drawn and emitted from; bent and twisted emitters on CPU and GPU without memory; lines along the edges of a model; colour and named values that travel from the import to the drawing.

**Simpler:** one list of shapes instead of three (emitter nodes, GPU spawn setting, Procedural Model); one implementation of the emitter formulas instead of two; a model that is drawn and emitted from is built once.

**Worse:**

- A simple emitter gets one more card in another graph. The shape choice hides it, but it is there when something must be changed.
- A shape by name cannot have a **radius for each particle**. Two of the 82 nodes in the samples have a wired radius. A radius that differs by particle is then a multiplication in Spawn.
- Names, sizes and directions must be made equal: an emitter has a radius and its circle stands in XY; a model has a size and its ring lies on the ground.

**Reasons not to do it, or only a part:**

- The gain of functions is largest for shapes that move. For a shape that stands still, a table of 30 to 60 KB, shared by all its instances on the CPU, is often good enough.
- The one shader source touches every procedural model and every GPU effect. If the trial in step 3 fails, **steps 1 and 2 are still worth it**. Then a bent emitter is a table and bare shapes stay formulas.
- 20 emitter spheres in the samples are random directions. They are maths and must **not** become shapes: they become *Random In Sphere*, which exists.

## 7. Steps

| | Step | Size | Risk | Before the release candidate? |
| --- | --- | --- | --- | --- |
| 1 | **Point Set as the first step of a plan**: triangles, normals, UV1, colour, slot numbers; the check of the triangle order; Engine Model -> Bend -> drawn in three engines | M | middle: normals and welds of imported meshes | yes, wanted, and it adds to the packet |
| 2 | **One list of shapes**: Emitter Sphere, Box, Circle and the GPU spawn setting become named shapes with Pick Inside, Surface, Edge or Points; Model pins take a shape by name; script for the samples | M | middle: many files, little arithmetic. Bare shapes keep today's formula, others are tables | **yes: names and saved files change** |
| 3 | **One source** for shapes and modifiers, C++ made from it; trial of the shape operation in three engines | L | **high**: shader build time, equal bits | the trial yes, the rest can wait |
| 4 | **Functions**: tail steps, density map, normals, the "why" line on the card | M | middle | can come later: files do not change, only the converter's choice |
| 5 | Topology rule **Mesh Edges**; Topology reads normals and named columns | S to M | low | later, it only adds |
| 6 | **Scatter**: a function gives N points as a table, for Topology and Copy to Points | S | low | later |
| 7 | Several materials on a drawn shape | M | with the material setup of #380 | later |

- Each step is useful alone. Steps 1 and 2 do not wait for 3.
- **#192's list:** Copy to Points and Sweep are built and stay. **Revolve** is one more head from (u, v), so it should be written after step 3, once. **Point Compute** is the same thing as a tail step that the author writes. Do it after step 4, and it works in emitters too.
- Today "a model that reads a Point Set cannot be the source of a Point Set" prevents circles. With step 1 it becomes a check for real circles, with both names in the error.

## 8. Questions for the user

1. **How much before the release candidate?** Recommended: steps 1 and 2, and the trial of step 3. Step 2 changes saved files and names; step 4 changes none.
2. **May Emitter Sphere, Box and Circle go away as nodes?** Recommended: yes. Positions become named shapes, random directions become *Random In Sphere*. A radius that differs by particle becomes a multiplication.
3. **Should particles be born on the smooth shape or on the drawn facets?** Recommended: smooth, with "Store as points" for the exact facets. Then adding a drawn model never moves the particles.
4. **An imported model with several materials: is one material enough at first?** Recommended: yes. The slot numbers are kept from the start, so several can follow without a new format.

## 9. What was measured, read and supposed

**Measured** (one Windows PC that did other work too, best of 41 runs of 20,000 points, GCC 15 with -O2; compare the numbers with each other only): the CPU times in section 3, with the real functions of Core and without the VM; the density table, on a 512 x 512 grid, with the real shapes and modifiers; GPU instruction counts and packet sizes, with the real converter, from small Spawn kernels; the counts of nodes in the samples, by a script.

**Calculated** from the layouts: bytes of tables, maps and bakes, the difference between smooth shape and facets, and "after" of the bundled effects. No effect was rebuilt.

**Read in the code:** section 1, the engines' ways to a mesh, the upload in Unity.

**Supposed, to be proved:** that one shape operation fits the GPU interpreter without a long shader build; that generated C++ gives the same bits as today; the cost on a GPU, where nothing was timed; that uneven noise is not visible; that imported normals survive as described; whether the triangle order needs turning. No engine was started.
