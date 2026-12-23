# Shapes in the Attribute Graph (#192)

Status: **decided by the user, 2026-12-23**, with all recommendations (section 8). Steps 1 to 5 of section 7 are built. It belongs to [#192](https://github.com/Libera-Works/LiberaFX/issues/192).

Builds on [Point Sets](point-sets-attributes.md), the [geometry plan](geometry-plan.md), [procedural nodes](procedural-nodes.md) and [splines](spline-point-sets.md). Section 9 says what was measured, read and only supposed.

## In short

- **An emitter has no list of shapes.** Shapes are made in the Attribute Graph. The emitter takes one by name and only chooses how to pick: Points, Surface, Edge or Inside. This is how node graphs for effects have worked for a long time: particles come from geometry. Emitting at one point stays as simple as it is.
- **Emitter Sphere, Box and Circle are gone as nodes, together with the shape list of a GPU Spawn step** (section 7, step 5). The converter keeps their formulas as the nodes `CpuParticleEmitterRuntime*`, which no menu offers. An older project opens with them as unknown nodes, and the export says what to use. The GPU operators of the same names are gone too (user, 2026-12-23): a kernel uses the texts of Sphere, Box or Torus Location ([GPU standard modules](gpu-standard-modules.md)).
- **A Sphere, Box or Circle without modifiers keeps today's formula** inside the converter: no table, no upload, exact inside, same places. The author sees one way only.
- **A shape made in the Attribute Graph is already there in the first frame.** It is built when the effect is loaded, before the first particle. A burst at time 0 works, on CPU and GPU.
- **The author sees what a shape can do** (solid, surface, lines, points), never how it is stored.
- **An imported model** goes Engine Model -> Attribute -> bend -> drawn, emitter, Field, Topology.
- **A sphere of 16 x 8 segments is enough for a round burst** when the particles fly along the normal; even 8 x 4 looks round.

## 1. What exists today

### Emitter shapes

| Shape | Where the points are | CPU | GPU |
| --- | --- | --- | --- |
| Sphere | **inside** the ball, even by volume | operation 0x43 | 20 instructions |
| Box | **inside** the box | operation 0x42 | 15 instructions |
| Circle | **on the line** of a circle in the XY plane | operation 0x44 | 9 instructions |

- CPU: `Core/Source/Particles/LbCpuParticleNodes.cpp:962`. GPU: `Converter/Gpu/GpuEmitterShapeLowering.cs`, for the nodes and for the shape setting of the Spawn step. No table, endless different points, and both draw the same random numbers.
- They give a place and a normal to one particle. **There is no shape behind them that a Topology, a Field or a drawing could read.**

The 105 bundled samples have 82 CPU emitter shape nodes:

| Goes into | Nodes | Becomes |
| --- | --- | --- |
| position | 43 | a named shape, picked Inside or Edge |
| position and velocity | 10 | the same; the velocity reads the same place or its Normal |
| velocity only | 20 | **Random In Sphere**. It is a random direction, not a shape |
| nothing | 9 | removed |

Two circles have a radius that is wired. No Spawn graph has two of these nodes. Five GPU programs use a shape.

### Point Set

`Core/include/liberafx/engine/PointSets/LbPointSet.h`: points, and triangles, lines or curve segments; Position, Normal, Tangent, UV0, UV1, Color and up to 16 named columns; material slots, skin, morphs and weights. Sources: Procedural Model, Engine Mesh, Skeletal Mesh, splines, points from the game, particles, events, topology, frozen points.

| From -> to | Today |
| --- | --- |
| Procedural Model -> Point Set | yes, but not with wired pins, and not when it reads a Point Set itself |
| Engine Mesh -> Point Set | yes, with triangles, UV0, UV1, colour and material slots |
| Point Set -> emitter | a place on the surface, a point, a point by number, a place along a curve. **Never inside** |
| Point Set -> Field | yes, as points with a colour |
| Point Set -> Topology | position and colour only (`Core/Source/Particles/LbCpuParticles.cpp:233`) |
| Point Set -> Procedural Model | places and normals only, for Copy to Points, or a curve for Sweep. The triangles do not come along |
| Point Set -> drawn model | **missing** |

### Is a Procedural Model ready before the first particle?

**Yes, when it stands still.** The steps in the code:

1. The converter writes the model's steps into the effect (`Converter/Cpu/PointSetTable.cs:505` and following). Wired pins are an error (:508), and so is a model that reads a Point Set (:510). **So that case is refused, not late.**
2. Core builds the plan and the points when it creates the particle world: `PointSetLibrary::load` ends with `refresh(0)` (`Core/Source/Particles/LbCpuParticlePointSets.cpp:535`), called by `CpuParticleWorld::create` (`LbCpuParticles.cpp:410`). Instances share the points of a still model (`sharedKey`).
3. The counts are given to Emission before the effect's start (`Core/Source/Host/LbSpawnableHostExecution.cpp:163`), and the first particles are born after that, in the advance at time 0 (:181).
4. In the same advance the GPU block is packed (`LbCpuParticles.cpp:721`; nothing is packed yet, so the first advance always does it). Each engine takes the block **after** the advance and **before** its first GPU birth.

| Engine | Takes the block | Then |
| --- | --- | --- |
| Unreal | `LiberaSpawnableRenderUpdate.cpp:445` | uploaded before all kernels (`LiberaGpuParticleDispatch.cpp:286`) |
| Unity | `LiberaFxRenderScope.cs`, `host.WorldFieldGpuData`, "as of this frame's advance" | `gpu.SetWorldFieldData`, before the kernels run |
| Godot | `LiberaFxGodotGpu.cpp:641` | `uploadWorldFields`, before the simulation |

`CpuPointSetMorph` and `GpuPointSetMorph` (test graphs since #368) already do it: one burst at the start, born on the points of a procedural sphere.

**When is something late?**

| Case | CPU particles | GPU particles |
| --- | --- | --- |
| Model stands still | first frame | first frame |
| Model that moves with time | **one frame late.** The particles run first (`LbCpuParticles.cpp:673`), the points move after them (:715). The first frame sees the shape of time 0 | this frame's shape |
| Restart | time 0 again (`LbCpuParticlePointSets.cpp:538`) | the same (`LbCpuParticles.cpp:1495`) |
| Engine Mesh | before the first step, given by the engine; not found is an error | the same |
| Set made of particles, events or topology | the previous frame | the previous frame |
| Child effect that was just spawned | the points are there. Only **Point Set Count** in its start burst may still be the old one | the same |
| *Drawn* Procedural Model that reads a Point Set (Copy to Points, Sweep) | built at the first update that has the points | the same |

## 2. What a shape can do

The author sees one of four marks, on the card, on the pin and as the form of the wire. "Table or formula" is an inner matter and is not shown anywhere.

| Mark | Which shapes | Emit from | Topology | Field | Draw |
| --- | --- | --- | --- | --- | --- |
| **Solid** | closed shapes made here: Sphere, Box, closed Cylinder, Cone, Capsule | Inside, Surface, Points | joins the points; Mesh Edges | yes | yes |
| **Surface** | Circle, Plane, Ring, tubes, open shapes; every imported model | Surface, Edge, Points | the same | yes | yes |
| **Lines** | splines, results of a Topology | Edge (along the line), Points | joins the points | yes | as a ribbon |
| **Points** | particles, events, points from the game | Points | joins the points | yes | no |

**What does not fit is grey and says why.** The choice stays visible, so nobody has to search for it. Every reason names what to do instead:

- Inside, open shape: "'Leaf' is open, so it has no inside. Use Surface."
- Inside, imported model: "The inside of an imported model is not known yet. Use Surface, or a Sphere or Box of about its size."
- Inside, strong bend: "'Horn' is bent too far to fill it. Use Surface."
- Edge of an open mesh: "The edge of 'Leaf' is not known yet. Use Surface." At first Edge works for a Circle without modifiers and for lines.
- Surface, points only: "'Sparks' has points without faces. Use Points."
- Mesh Edges, lines or points: "'Rail' has no faces, so it has no edges to follow."

The mark is worked out from the result, not from the name of the shape: a Sphere with a hole is open. The editor already runs the model through Core for the counts on the card (`Editor/Services/PointSets/PointSetCardStats.cs`), so it can ask there. When a change takes away what a reader uses (a Sphere becomes a Plane, the emitter says Inside), the export stops with the same sentence. It does not quietly use the surface.

### The formula inside (not shown to the author)

- **When:** a Sphere, Box or Circle card **without modifiers**, that a particle reads with Inside (Sphere, Box) or Edge (Circle). The converter writes the operations of today with the same random draw, so the places are the same to the last bit. Size and position are numbers in the formula.
- Surface of a bare Sphere or Box can be a formula too. Points always needs the table.
- **Each reader is decided alone.** If a Topology joins the points of 'Ball', it gets a table, and the emitter keeps the formula. Adding a reader never moves the particles.
- **Adding a modifier changes to a table.** The particles then get other places, but the shape has changed anyway. **Inside must survive this**, or a ball that is bent a little can no longer be filled. That is why step 4 below belongs to the change.
- A circle stands in XY as an emitter and lies on the ground as a model. The Circle card gets a **Facing** setting, and the script sets it. An emitter has a radius, a model a size: the card shows the radius for Sphere and Circle.

### Inside for a solid shape with modifiers

A table can be filled exactly **if a middle point sees every face**. Each triangle and the middle make a small pyramid. Pick a pyramid by its volume and a random place in it. This needs one running sum of volumes, as the surface has one of areas. The test looks at the finished faces: closed, and all pyramids turned the right way. Small bends and noise pass. A Torus, a Knot and a strong bend fail, and Inside is grey for them until the grid of inner cells exists (section 7, later candidates).

- A place inside has no triangle, so a **Location** cannot hold it (its four values are full, `LbPointSet.h:39`). Inside gives Position, and as Normal the direction from the middle, for every solid as for the bare Sphere and Box. Surface gives the normal of the skin.
- First only for shapes that stand still, and not for imported models. The test would pass for a simple imported model, but then the mark would differ from model to model for reasons the author cannot see.

## 3. A shape directly in the Attribute Graph

### What is missing

Today: add **Procedural Model** and **Point Set Output**, open the model, choose the shape inside its Flow, go back, wire, name it; then in Spawn **Point Set Sample -> Read Point Attributes -> Position**. The model there is already independent of the Effect Graph and needs no asset. So only this is missing:

| | Missing | Kind of work |
| --- | --- | --- |
| a | A **Shape** card for each common shape in the add menu: Sphere, Box, Circle, Cylinder, Cone, Torus, Plane, and "more" | editor |
| b | Shape, size, segments and the list of modifiers **on the card**, with the picture and the mark. "Open as graph" for the rest | editor |
| c | The name on the card itself, so a simple shape needs no Point Set Output | editor, converter |
| d | **Emit from Shape** in Spawn: name, Pick, follows the emitter; gives Position, Normal, Location | editor, converter, on existing operations |
| e | The same choice in the GPU Spawn step, in place of its own list (`Converter/Gpu/Model.cs:17`) | editor, converter |

**The card is the Procedural Model with its first page on the front.** It saves the same node with the same graph and makes the same steps in the package. No second kind of model.

**One click from the emitter:** the name list of Emit from Shape ends with *New: Sphere, Box, Circle...*. It makes the card in the Attribute Graph, names it and selects it. The size can be changed right there in Spawn, so a simple emitter never needs a visit to the other graph.

```
Attribute:  [ Sphere 'Ball'   Solid                 ]        Spawn:  Emit from Shape 'Ball'
            [ Radius 1       Segments 32 x 16       ]                Pick: (Inside) Surface Points
            [ + Bend 40   + Noise 0.1               ]                -> Position, Normal, Location
```

- A modifier with a speed turns it into a moving shape, and the card says so: "Moves: CPU particles see it one frame later."
- A size from a wired pin stays refused at first (`PointSetTable.cs:508`). A **radius for each particle** becomes a multiplication in Spawn: a circle of radius 1, its Position times the value.

### What it costs

| | Sphere, Box, Circle without modifiers | Any other shape |
| --- | --- | --- |
| Memory | none, as today | Sphere 32 x 16: about 61 KB, shared by all instances on the CPU |
| CPU time of a birth | 68 ns, as today | 56 to 83 ns |
| GPU | the instructions of today | fewer instructions, and the table in the GPU block |

In Unity the whole block is uploaded **again each frame for each GPU system**. For one effect that is no matter, but 60 instances of a GPU effect with a bent sphere send several MB a frame. Upload it only when it changed, before this way is recommended for GPU swarms.

### How many segments does a round burst need?

**Measured in Core**, with the Sphere of the geometry plan and 2,000,000 picks on its surface. "Off" is the angle between the normal that a particle reads and the true direction from the middle.

| Segments | Points / triangles | Normal: largest off | Normal: mean off | Face normal: largest off | Smallest radius of a place |
| --- | --- | --- | --- | --- | --- |
| 8 x 4 | 45 / 64 | **8.7°** | 4.6° | 30.4° | 0.863 |
| 16 x 8 | 153 / 256 | **4.1°** | 1.6° | 15.7° | 0.963 |
| 32 x 8 | 297 / 512 | **3.7°** | 1.3° | 12.5° | 0.976 |
| 32 x 16 | 561 / 1,024 | **1.9°** | 0.4° | 7.9° | 0.990 |
| 64 x 32 | 2,145 / 4,096 | 0.9° | 0.1° | 4.0° | 0.998 |

- **The normals are smooth, also at the seam and the poles.** Vertices in one place have the same normal (no difference found). The poles point exactly along the axis. The seam is as good as every other column.
- **They are not exact.** Core adds the normals of the neighbouring triangles by their area, and a square of the grid is cut along one diagonal, so a normal leans a little to one side.
- Share of the directions in the wrong place (the random noise of the test alone gives 2.9 %): 8 x 4 has 8.0 %, 16 x 8 and 32 x 8 have 4.2 %, 32 x 16 has 3.2 %, 64 x 32 has 2.9 %.

**Pictures**, drawn by a small program and not by an engine, with 400 and 3,000 particles:

| The particle flies along | Looks like the formula sphere from |
| --- | --- |
| the smooth **Normal** (read from Core) | 8 x 4 |
| its own place (raw position) | above 16 x 8; up to there corners can be seen |
| the normal of the flat face | not even at 64 x 32: a grid can be seen |

So: **the Sphere card starts with 32 x 16**, twice the rows of 32 x 8 (whose triangles are long and thin), and Emit from Shape offers Normal as the direction. For a burst alone 16 x 8 is enough. The outline of a *drawn* sphere needs more than a burst.

## 4. The imported model

`Engine Model -> Attribute -> transform -> Procedural Model / emitter / Field / Topology`. The rule of #380 fits: a drawn Engine Model stays the engine's own, and it is never plugged **directly** into a Procedural Model. Through Attribute it may go anywhere.

| Value | In the Point Set today | In a plan | Needed |
| --- | --- | --- | --- |
| Points, triangles | yes | places only | a first step that takes the whole set |
| Normals | yes | made again from triangles | keep the imported ones while no step moves a point; after that make them again, keeping hard edges where the import split the vertices |
| UV0 | yes | yes | take the imported one |
| UV1, colour, named columns | yes | no | columns that Merge, Array, Subdivide and Copy to Points copy or blend |
| Material slots | yes, by name | no | a slot number a triangle. Drawing uses one material at first (section 8) |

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
| **Material slots** | one material at first (section 8) |
| Sharing | a model that reads a Point Set belongs to one effect instance. 60 instances have 60 copies, unless the plan learns to share by mesh |

**To check first:** `setPointSetMesh` converts positions, normals and tangents to effect space, but hands the triangle order over unchanged (`LbCpuParticleHostPointSets.cpp:117`). For points this does not matter. For drawing, a mirrored basis could turn the faces inside out.

To bend one imported model **differently for each particle**, this route is wrong: that is vertex movement in the material (#379).

## 5. CPU, GPU, Direct Draw

- Emitters, Field, Topology, Constraint and drawing read a shape as they read a Point Set today, on CPU and GPU, with the same places on both.
- **Moving meshes stay GPU-only.** An emitter follows a skinned mesh as today.
- **An empty or missing shape** does what a Point Set does today: nothing is drawn or joined. The converter refuses an unknown name.
- **Domains stay independent.** Attribute makes and moves shapes. Topology only joins points. Emission only picks places. Drawing only draws.

## 6. Before and after

```
1. A ball of particles
before   Spawn:      Emitter Sphere (radius 1) -> Position
after    Attribute:  [Sphere 'Ball' · radius 1 · Solid]
         Spawn:      Emit from Shape 'Ball' (Inside) -> Position          same places, no table

2. An imported model, bent, drawn and used as emitter (step 6)
before   not possible
after    Attribute:    [Engine Model 'Statue' · Surface] -> [Bend 40] -> 'Bent statue'
         Direct Draw:  Model = 'Bent statue'
         Spawn:        Emit from Shape 'Bent statue' (Surface; Inside is grey)

3. Lightning along the edges of a model (step 7)
before   Topology:   Source 'Statue' -> Spatial      the arcs jump through the air from an arm to the body
after    Attribute:  [Engine Model] -> [Noise, moving] -> 'Statue'      at most 16,384 vertices, because it moves
         Topology:   Source 'Statue' -> Mesh Edges -> ◆ Arcs
```

## 7. Steps

| | Step | Size | Risk | Before the release candidate? |
| --- | --- | --- | --- | --- |
| 1 | **Shape card** in the Attribute Graph (section 3, a to c) | S to M | low: same node, same steps in the package | **yes** |
| 2 | **Emit from Shape** for CPU and the GPU Spawn step, one click for a new shape, the four marks, grey choices with reasons (d, e) | M | middle: many places in the editor | **yes** |
| 3 | **The formula inside** for a bare Sphere, Box and Circle, on CPU and GPU; Facing and radius on the card | S to M | low: the operations stay as they are | **yes**, without it effects get heavier |
| 4 | **Inside for solids with modifiers** (pyramids) | S to M | low to middle; one more table in the GPU block | wanted. Without it Inside is grey as soon as a modifier is added |
| 5 | **The change:** a script converts the samples and templates; Emitter Sphere, Box, Circle and the GPU shape list go away; docs and tutorials | M | **middle to high**, see below | **yes: names and saved files change** |
| 6 | **Point Set as the first step of a plan**: triangles, normals, UV1, colour, slot numbers; the check of the triangle order; Engine Model -> Bend -> drawn in three engines | M | middle: normals and welds of imported meshes | wanted. It only adds |
| 7 | Topology rule **Mesh Edges**; Topology reads normals and named columns | S to M | low | later, it only adds |
| 8 | Several materials on a drawn shape | M | with the material setup of #380 | later |

**Order.** 1, 2 and 3 first; they can be built and tested while the nodes still exist. Then 4, then 5. Steps 1 to 5 reach users in one release, so nobody ever sees two ways. **5 waits for 1 to 3**: the nodes never go before their replacement is there. 6 does not depend on 5 and can be done beside it.

**At risk in the change (step 5):**

- **The look of the samples.** For positions there is a hard test: the converted sample must give the same places to the last bit, on CPU and GPU. For the 20 random directions this is not possible: Emitter Sphere draws with a reserved sample number, 0xffffff01, which does not fit into the Float pin of Random In Sphere. The spread is the same, but each particle flies another way. The reference pictures of those 13 samples must be made again and looked at.
- **Position and velocity from one node** (10 nodes) must stay one draw: both read the same Emit from Shape.
- **Clicks.** A simple emitter gets a card in another graph. The one-click way must be good, or beginners lose. Try the first tutorial with it before the nodes go.
- **A shape is shared.** Two emitters that name 'Ball' both change when its radius changes. The size field in Spawn has to say "used by 2", with *Make a copy*. The script gives each old node its own shape.
- **Files of users** made with a prerelease are not carried over; the message says what to make again. After the release candidate this would need a conversion.
- **Edge** has one full meaning only for a Circle and for lines at first.

With step 6 the error "a model that reads a Point Set cannot be the source of a Point Set" becomes a check for real circles, with both names in the message.

### Later candidates

- **Inside of any closed model.** Divide its box into at most 32 x 32 x 32 cells and keep the numbers of those that lie inside: 16 bits each, so at most 64 KB. A birth picks a cell and a place in it. The edge is as rough as a cell, thin parts can vanish, and the mesh must be closed. It turns an imported statue from Surface to Solid, and also fills the Torus and the Horn. **M.**
- **Formulas for bent shapes.** Nine modifiers (Transform, Twist, Bend, Taper, Wave, Swirl, Noise, Round, Mirror) already work on one point alone (`ProceduralModelEvaluation.cpp:84`), so sphere -> bend -> noise could be worked out for each birth. It gives endless points, no upload, and shapes that move for free. It needs the arithmetic once for C++ and shaders (**L, high risk**: build time of the interpreter shader), then the steps themselves (**M**), with a map of areas to stay even: an even sphere bent by 90° has 14.3 % of its particles in the wrong place without a map and 1.0 % with 32 x 32 cells (4 KB). On the CPU it is slower than the table. Vertex movement ([#379](https://github.com/Libera-Works/LiberaFX/issues/379)) needs the same shader source; decide it there. The author would see no difference.
- **Edge of any open shape**: the triangle sides that belong to one triangle only, as lines. **S**, best with Mesh Edges.
- **Scatter**: N random places on a shape as a Point Set, for Topology and Copy to Points. **S.**

### Refused: a shape as Fourier waves

The idea was to keep any form as a sum of waves in three dimensions. Two reasons against it:

- **Soft edges.** A sharp edge needs endlessly many waves. With few, corners get round and ripples appear beside them. 32 waves in each direction already need as many numbers as a grid of 32 x 32 x 32.
- **It answers the wrong question.** It tells whether a given point is inside. An emitter needs the opposite: *give me* a point inside. That would be tried again and again for each particle, or need a table of cells, and then the table alone is enough.

## 8. Decided (2026-12-23)

1. **An emitter has no shape list.** It takes a shape from the Attribute Graph by name and chooses Points, Surface, Edge or Inside. Emitter Sphere, Box and Circle go away in step 5, not before.
2. **Steps 1 to 5 come before the release candidate**, together. Step 6 comes too if there is time.
3. **The random directions of 13 samples may come out differently**, with the same spread. The change is listed, as every changed result is.
4. **The Sphere card starts with 32 x 16 segments.**
5. **A moving shape is one frame late for CPU particles**, and the card says so. The order inside a frame does not change.
6. **An imported model has one material at first.** The slot numbers are kept from the start, so several can follow without a new format.
7. "Table or formula" is not shown. A choice that does not fit is grey, with its reason.

## 9. What was measured, read and supposed

**Measured** on one Windows PC, no engine started: the angles in section 3, by a small native program with the real `geometry_plan::Plan` and `PointSet::sample` / `read`; the shares of directions, 400,000 picks in 32 x 64 fields of equal size; the pictures from those same directions (Normal) and from a model of the mesh in Python (raw position, flat face), judged by eye. Counts of nodes in the samples, by a script. From the first version of this study: CPU times (the PC did other work too, best of 41 runs, without the VM; compare them with each other only), the density with and without a map, GPU instruction counts.

**Calculated** from the layouts: memory of tables, bakes and cells.

**Read in the code, not run:** the order in the first frame, in Core and in the three engines; when a set is late; the engines' ways to a mesh; the upload in Unity (the other two were not read for repeated uploads); the reserved sample number.

**Supposed, to be proved:** that the Shape card can keep today's saved node; that converted samples give the same places to the last bit; that "the middle sees every face" is good enough for the common solids after small bends; that imported normals survive as described; whether the triangle order needs turning. Nothing was timed on a GPU.
