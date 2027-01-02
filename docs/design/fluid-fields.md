# Fluids and Flow Maps as ordinary Fields (#455)

Status, 2026-12-24: stages 1, 2 and 3 of section 10 are done (cost of stage 1: section 9.1). A small trial ran before it in Core and Godot (section 9); it is not landed. The user answered the questions of section 11 on the same day.

Decided by the user on 2026-12-24:

- The velocity of a fluid both **mixes** with other Fields and **moves the place** where they are read.
- A fluid gives **velocity, density and temperature**.
- **One wire carries everything**; the card that receives it chooses. More outputs only where things really part. Inputs grow only on cards that gather.

## 1. In short

- Fluid 2D, Fluid 3D and Flow Map Field become **rows of the Field table**, like Noise or a Primitive. They get one output pin.
- A row of a fluid is a **grid**. Collect Libera Fluids and Particle Field already read such a grid, on the CPU and on the GPU, with one formula each. Nothing new reads it.
- A GPU reader gets the grid **on the GPU, in the same frame**: the engine copies it into the reader's World Field buffer. Pack word 27 (#140) already keeps a place there that the CPU never uploads.
- A CPU reader gets it by the read-back that exists: **2 to 3 frames late**, and only when something on the CPU reads it.
- One new small card, **Carry Field**, reads one Field at the place from which a flow brought it.
- The special ways go: `sampleField`, `fieldInside`, the field slots of GPU particles, and the turning of Flow Maps into textures of each particle.

```
   +----------+
   | Smoke    |  Fluid 3D
   +----+-----+
        | velocity, density, temperature in one wire
        +---------------------------+
        |                           |
   +----v-----+   +----------+      |
   | Carry    |<--| Noise    |      |      Carry takes the velocity.
   +----+-----+   +----------+      |
        |                           |
   +----v---------------------------v---+
   | Composite: Multiply, by Density    |      Composite takes the density.
   +----+-------------------------------+
        |
        v   read by name: GPU particles, CPU particles, forces of another fluid
```

## 2. How it was before

| Way | Who reads | How | Late |
|---|---|---|---|
| `sampleField("velocity", p)` | GPU particles of the scope | the full texture or buffer of the fluid in one of 4 texture slots | same frame |
| Collect Libera Fluids | CPU and GPU, all effects, by tag | coarse grid, read back, then uploaded again for every GPU reader | 2 to 3 frames, also on the GPU |
| Flow Map Field | GPU particles of the scope | `FlowMapFieldLowering` makes a texture and other operators of each reader | none (it stands still) |
| World forces of a fluid | the fluid itself | a list of Field names in the settings of the fluid | as the Field |

- `LocalFieldLowering.Hoist` takes fluids and Flow Maps out of the Local Field graph before the Field table is made. That is why a wire between a fluid and a Field is an error.
- So a fluid's velocity can move a particle, but nothing can be done with it before the particle reads it.

## 3. The row in the Field table

A row for all three cards. For a fluid it is a **Collect Libera Fluids of one fluid** (kind 8), with a tag inside that nobody can choose and only for its own effect. So there is no new kind: the grid, its copy, its read-back and its readers are those of stage 1. The row holds:

| Part | Fluid 2D | Fluid 3D | Flow Map |
|---|---|---|---|
| Who fills it | the fluid program of this scope (container, node) | the same | a small kernel that reads the texture once |
| Changes | every step | every step | never |
| Cells | x, y, 1 | x, y, z | u, v, 1 |
| Values a cell | velocity, density, temperature | the same | velocity; density 1 inside its rectangle, temperature 0 |
| Settings | Strength | Strength | Strength (today's Scale) |

- **Who has a row**: a fluid of a Local Field graph that is wired from its Field output, or read by its name. Every other fluid has no row, no tag and no grid.
- **Place and turn** come from the card's matrix pins, as today. A fluid row has a matrix of its own for each frame. The trial had no turn; the header needs the three rows that turn a velocity from the box to the world, because the GPU no longer passes through the CPU code that does it today.
- **Inside** is 1 in the box. **Influence** is the density, cut at 1, as Collect Libera Fluids does now.
- **Particle Field** and **Collect Libera Fluids** keep their cards. In Core they bind to the same grid block, so there is one reader.
- `Hoist` stays only to find the programs that must run (a fluid is still a GPU program of its scope). It copies the program out and leaves the row; it no longer refuses wires.

## 4. What a wire carries

The wire is a Field: everything a Field can answer at a place. Two answers are new, **Density** and **Temperature**. Every other kind answers Density = Influence and Temperature = 0. Where fluids or Fields are added, the stronger density counts and the temperatures add, as Influence and Velocity do.

| Card that receives | What it takes |
|---|---|
| Carry Field, input Flow | Velocity |
| Composite Add, Blend, Max, Min | everything, as today |
| Composite Multiply, input B; Blend, input Weight | a new setting **By**: Influence (first), Density or Temperature |
| Simulation Field, input Source | Force, as today |
| World Field node, `worldField("Smoke:temperature", p)` | an output each, as today |

**Carry Field** is one card with one job:

- Inputs: **Field** (what is carried) and **Flow** (who carries it). Setting: **Seconds**.
- It reads Field at `p - velocity * age`. The age runs from 0 to Seconds and starts again. Two such readings, half a turn apart, are mixed, so that nobody sees one start again. Pictures drawn with Flow Maps have done this for years.
- **Each reading takes another part of a Noise.** The first version read the same part each time, and the film showed it: the pattern moved up and came back 8 times a second (2 / Seconds). The part follows from the number of the reading, so a jump in time and a loop show the same. Where the flow goes less than one cell of the Noise in Seconds, the part comes back to the Noise's own place, so there is no edge between moving and still places. Two parts that have nothing in common have a paler mix; the Noise gets louder by just that much, so the contrast does not beat either. Another phase at each place was tried as well: it hides the common beat, but the upward motion is lost. Other Fields have a place of their own and are not moved.
- It is not a memory: nothing is stored, any place can be asked at any time, and a loop or a seek gives the same picture.
- Seconds must be short beside the size of the flow. In the trial 2 m/s in a box of 1 m tore the noise into threads at 1 s and looked like smoke at 0.25 s. First value: 0.25 s.

Composite chains become a short **list of readings** instead of "first and folds": each step reads one Field at the current place and folds it, or moves the place. Then Carry can stand anywhere in the chain. In the shader it stays one loop with one call of the large evaluation (#195). Everything before the Carry is read twice, once at each of its two places, so a chain holds **at most one** Carry: two would read the start of the chain four times.

## 5. Who reads where

| Reader | Way | Late |
|---|---|---|
| GPU particles, same scope or a child | grid copied into the reader's buffer after the fluid stepped | same frame |
| Fluid that reads a fluid | the same copy, before the second fluid steps | same frame, see section 6 |
| GPU particles of another effect (Collect Libera Fluids) | the same copy, from the frame before | 1 frame (today 2 to 3) |
| CPU particles, Constraint, Simulation Field, Collide on the CPU | read-back | 2 to 3 frames |

- The compiler follows the wires and marks each grid: read on the GPU, on the CPU, both, or by nobody. **Nobody: no grid, no copy, no read-back.** Today a tagged fluid is asked in every frame whether somebody collected it; for the effect's own rows this is known when it is built.
- The card says it as today: "GPU read-back, 2 to 3 frames late, about N KB a frame", only when a CPU reader exists. A CPU reader that reaches a fluid through a Composite or a Carry is late too, so its node shows the same line.
- CPU and GPU particles that read one fluid see it at different ages. That is the price of not waiting for the GPU. It is shown, not hidden, and not predicted.

## 6. Order in one frame

1. CPU: Fields are collected, CPU particles and Point Sets step. Fluid grids are those that were read back last.
2. GPU: World Field buffers are uploaded up to word 27.
3. Fluids step, **in the order of their wires**. After each one: its coarse grid is made and copied to its GPU readers.
4. GPU particles step.
5. Read-back starts where a CPU reader exists.

**Loops.**

- A loop without a fluid (Composite A feeds Composite B feeds A) stays an error. Nothing in it has a yesterday.
- A loop through fluids is allowed. **Every fluid in the loop reads the grids of the frame before.** Not only one of them: then it does not matter who comes first, and the result does not depend on the order of the cards. The card says "In a loop: reads the frame before".
- A fluid that reads its own velocity is the shortest loop, with the same rule.
- With several substeps in a frame all substeps read the same grid.

## 7. Nested effects and World Fields

- **Scopes** stay as decided: a scope reads its own Fields and those of its parents. A child particle that reads a fluid of its parent gets the parent's grid copied. Each child instance with a fluid has a grid of its own.
- **Other effects** read only what is tagged, through Collect Libera Fluids. Effects have no order, so they read the frame before. For this a tagged fluid that somebody on the GPU collects keeps its last grid in a buffer of its own. Today the grid lies in a work buffer that the next step writes over.
- **A placed effect** keeps its own rows (#377); the copy goes by effect and scope, as the read-back does.

## 8. Limits and costs

| What | Limit |
|---|---|
| Grid for the CPU | as today: 64 cells an axis, 32768 in all, 512 KB for velocity and density |
| Grid for the GPU | 64 x 64 x 64 for Fluid 3D, 256 x 256 for Fluid 2D |
| Temperature | no room of its own: density and temperature share the fourth number of a cell, 15 bits each (0 to 65504, 0.05 % exact) |
| Fluids in a Collect | 8, as today |
| Steps in a chain | 8, as today; a Carry counts as one |
| Texture slots of a GPU particle | fluids and Flow Maps no longer take any of the 4 |

- Memory: one copy of the grid for each GPU system that reads it. Ten systems that read one 32 x 32 x 32 grid hold 5 MB.
- A fluid read at full size today is read from a coarser grid afterwards. For a flow this is hard to see. For a sharp edge, such as the surface of water that the drops of the spray effect ask for, it is not. See question 2.

## 9. The trial

Branch `trial/455-carried-noise`, not to be landed: Core and Godot 4.8, a Fluid 3D of 64 x 64 x 64 cells (grid 32 x 32 x 32), a Noise carried by it, still particles that show the noise as brightness. The Carry was written as a sixth operation of Composite, the source was Collect Libera Fluids of the same effect.

**What it proved**

- One wire is enough: noise carried by smoke works for GPU and CPU particles from the same rows.
- The copy on the GPU gives **the same picture as today, two frames earlier**. The speed of the smoke drawn by GPU particles was compared picture by picture: frame n with the copy and frame n + 2 with the read-back were equal in every pixel, for 53 frames in a row.
- With the read-back switched off the picture of the GPU reader did not change. So a GPU reader needs nothing from the CPU.
- No new binding and no new buffer in the engine: about ten lines copy the grid to its place behind word 27.

**What it cost**

| | Measured |
|---|---|
| One reading on the CPU, one thread | noise 0.10 to 0.11 us, fluid 0.06 us, carried noise 0.32 to 0.34 us |
| Packing one grid for a GPU reader, CPU | 63 us with the cells, 3 us when they stay on the GPU |
| Frame, 500,000 GPU particles | noise 5.5 to 5.6 ms, carried noise 5.9 ms |
| Frame, 40,000 GPU particles that read the carried noise | today's way 2.78 to 2.80 ms; copy and read-back 2.90 to 2.92 ms; copy alone 2.85 to 2.88 ms |
| Frame, 8,192 CPU particles | noise 2.68 ms, carried noise 2.9 to 3.5 ms |

The frames are wall-clock times of a whole frame in Godot. The machine was not quite quiet (the measuring tool warned), so read them as sizes, not as exact numbers. The CPU times are from a program that reads one million places.

**What it changed in this design**

- The copy is **not** faster for the whole frame: about 0.1 ms slower here, although the CPU packs less. The particles now wait for the fluid of their own frame (measured in section 9.1). The gain is the two frames, the freedom from the read-back and 512 KB less to upload, not speed. Stage 1 measures it again in all three engines.
- Seconds starts at 0.25, not 1 (section 4).
- The three rows that turn the velocity must be in the grid's header (section 3).

**Not tried:** Unreal and Unity, a Fluid 2D or Flow Map, a turned or moving fluid, a fluid that reads a fluid, several readers, other effects, a set of GPU Point Sets in the same buffer.

### 9.1 Stage 1: what the copy costs

Godot 4.8, 40,001 GPU particles that read the speed of a Fluid 3D of 64 x 64 x 64 cells (grid 32 x 32 x 32). Middle value of 5 runs of 600 frames on a quiet machine; the runs differ by 0.01 ms, once by 0.03 ms.

| What the reader gets | Frame |
|---|---|
| Before stage 1: the grid read back and uploaded again, 2 frames late | 2.764 ms |
| **Stage 1: the grid of this frame, copied on the GPU** | **2.837 ms** |
| For comparison: the same copy, from a buffer that the fluid does not write | 2.716 ms |
| For comparison: no copy | 2.710 ms |

- **The copy is not what costs.** With it or without it the frame differs by 0.006 ms.
- **Waiting costs 0.12 ms.** Before, the GPU could run the particles while the fluid still stepped, as they read an old grid. Now they read what the fluid has just made, so the GPU must finish the fluid first. No other way to copy removes this; only an older grid does.
- What is saved (no read-back, no upload of 512 KB) is 0.05 ms, so 0.07 ms are left. This is the price of the flow of the same frame, and it was kept.
- A reader in another effect takes the grid of the frame before.
- The picture is that of before, two frames earlier: compared at four frames, equal in every pixel.

### 9.2 The larger grid for GPU readers

A GPU reader gets a grid of its own size (section 8); the CPU keeps the smaller one, as it has to be read back. The fluid makes only the grids that somebody reads.

| | CPU grid | GPU grid |
|---|---|---|
| Fluid 3D of 64 x 64 x 64 | 32 x 32 x 32, 512 KB | 64 x 64 x 64, 4 MB |
| Fluid 2D of 256 x 256 | 64 x 64, 64 KB | 256 x 256, 1 MB |

- Each GPU system that reads the fluid has a copy of this size in its World Field buffer. A fluid that other effects read keeps the grid of the frame before as well.
- The frame time of both sizes is measured in the quiet window.

## 10. What goes, and the stages

One implementation is left: a grid block in the World Field data, one function in Core, one in `WorldField.lsl`.

| Today | Afterwards |
|---|---|
| `sampleField`, `fieldInside`, `GpuProgram.Fields`, the slot kind Field2D and the field mapping in three engines | gone; `worldField("Smoke:velocity", p)` |
| `FlowMapFieldLowering` | gone; the Flow Map is a grid that is filled once, from the whole texture: where an engine brings the large copies in later, it waits for them, at most 120 steps (`fluid2DWaitsForMap`) |
| `sampleFlowMap` on a texture of a particle | gone with stage 5; Flow Map Field does the same |
| World forces, a list in the fluid | one input pin, **Pushed by** |
| Collect Libera Fluids, CPU cells packed and uploaded for GPU readers | stays; GPU readers get the copy |
| The error "Fields and fluids do not connect by wires" | gone |

| Stage | What | Size |
|---|---|---|
| 1 (done) | The grid block copied on the GPU, in Core and three engines, for Collect Libera Fluids. No new card. | medium |
| 2 (done) | The row of a fluid, output pins on Fluid 2D and 3D, marks for CPU and GPU readers, Density and Temperature | large |
| 3 (done) | Carry Field, the list of readings, the setting By | medium |
| 4 (done) | Order of fluids, loops, a fluid pushed by a fluid | medium |
| 5 (done) | Flow Map as a grid: a Fluid 2D that stands still and is filled once from the texture | small |
| 6 (done) | The old ways go; samples, MCP tools, pages; the projects that use `sampleField` are converted | medium |

Stage 1 helps effects that exist now and proves the way in Unreal and Unity. Stages 2 and 3 together are the first that a user sees.

## 11. Questions, all answered as recommended (2026-12-24)

The user decided 1 to 5 as recommended; 6 follows from the rule that there are no shims.

1. **Carry as a card of its own, or a pin "Moved by" on every Field card?** Recommended: a card of its own. It follows "small Field nodes, combined", works for every Field at once, and no card gets a pin that is mostly empty.
2. **How fine is the grid that GPU readers see?** Recommended: a limit of its own, 64 x 64 x 64 for Fluid 3D and 256 x 256 for Fluid 2D, so that most fluids are read at full size; the CPU keeps the smaller one. Such a 3D grid is 4 MB for each reading system. The other choice is the CPU's grid for all: less memory, but water edges and small swirls get soft.
3. **What pushes a fluid: the list World forces, or an input pin?** Recommended: one input pin **Pushed by**; several Fields go through a Composite. The list would be a second way to say the same.
4. **Does `sampleFlowMap` on a particle's own texture stay?** Recommended: it goes with stage 5, as Flow Map Field does the same and CPU particles can then read it too.
5. **How thick is a Fluid 2D?** Today a GPU particle reads it at any distance from its plane, and Collect Libera Fluids only within one coarse cell. Recommended: a setting **Depth** on the card, in metres, 0 = any distance, the same for every reader. A new card starts with 0; the conversion gives cards that are already tagged for other effects one cell, so they look as before.
6. **May the frozen project `GpuFluidVelocity` in Tests/PastAssets be converted once?** It uses `sampleField`. Recommended: yes, as for the shapes; there is no shim.

## 12. A Procedural Material reads the picture of a Fluid 2D (#488)

Built 2026-12-26. A flow bends a flame: the texture pins (Texture 0, 1, ...) of a Procedural Material take the outputs of a Fluid 2D, as the texture pins
of an Engine Material do.

**How it is connected.** As for an Engine Material: on the fluid, under **Display**, choose the material, its texture and the output
(`fluid-consumer-bind`). The fluid must be in the same scope as the material. A pin with a wire and a fluid at once is refused.

**What the material sees.** The converter puts these rules into the program, so no engine can differ:

| | Rule |
|---|---|
| Place | U grows to the right, V grows downwards, as in every picture. (0, 0) is the upper left corner of the fluid. The solver's first row is the lowest, so the program turns V |
| Edge | The place stops at the middle of the outermost cells. A fluid does not tile, unlike a Procedural Texture |
| `FieldOutput` | Raw numbers. Red: velocity to the right, green: velocity upwards, in metres a second along the fluid's own axes, with a sign, no limit; 0 is still. Blue: density or water depth. Alpha: temperature |
| `DyeOutput` | The colour times its opacity |
| `ColorOutput` | The colour with straight opacity. The program reads the dye and divides it, because the rows of the engines' own colour picture differ |

**Axes.** The numbers are along the fluid's own axes, and a picture is moved along its own U and V. The two agree for a sprite that faces
the camera beside an upright fluid that the camera sees from the front. A sprite that is turned or mirrored turns or mirrors the
bend with it, and a turned effect turns the fluid but not a sprite that faces the camera. The material does not turn the vector: it
does not know the place of either.

**Number format.** `FieldOutput` is a 32-bit float picture in every engine and `DyeOutput` a 16-bit float one, mobile renderers included.

**Displace.** *Read map as* gets a third choice, **Velocity**: 0 is still, and the picture moves with the flow. Strength is the part of the
picture that it moves for each metre a second. *Amount* and *Vector* stay as they were (0.5 is still).

**Package.** An entry of a material's `textures` gets an optional `outputId`, `DyeOutput` or `FieldOutput`; `producerNodeId` is then the
fluid. Without it the entry is a Procedural Texture, as before, so old packages load and all versions stay 1. Core checks that the producer is a
Fluid 2D of the scope. An older runtime refuses such a package ("names no Procedural Texture"); it never draws it wrongly.

**ABI.** `LiberaProceduralResource` gets one pointer at its end, `textureOutputs`: for each slot 0 (a Procedural Texture) or the number of
`LIBERA_GPU_OUTPUT_*`. `structSize` tells an older library from a newer plugin, and the call is then refused with a text. An engine then asks the function that Engine Materials use for the live picture. The list
`generatedDrawBindings` does not fit: it names draws, while one material can stand on many draws, has copies with linked particle values
and gets its slots at export.

**In the engines.**
- A material that reads a fluid has no identity, so two effects never share it. Each instance reads the fluid of its own scope.
- The fluid steps before the scope's draws, so a draw sees the picture of the same frame.
- Before the first step the pin holds a black, transparent picture: no velocity and no colour. White, as for an empty slot, would be a wind.
- Where the fluid is off (quality tier or Feature Level), a material that reads only `FieldOutput` stays drawn and reads the black
  picture: no wind, but still a flame. A draw whose material reads `DyeOutput` or `ColorOutput` is off with the fluid, as with an Engine
  Material (#391): without the colour there is nothing to show.
- A material without a fluid has the same program, package bytes and work as before.

**Refused at export, with the card's name:** a Sprite Flipbook on a fluid, a fluid of another scope, a wire and a fluid on one pin.

**Where no fluid runs** (Unreal's mobile renderer below Shader Model 5, Godot's Compatibility): the same rule. The flame stays, in still air.

**Along which axes it bends.** The picture goes with the flow along the sprite's own right and up. *Facing* gives a sprite the right of the camera,
so beside an upright fluid the flame leans as the wind blows when one looks along +Z, and against it from behind. No rule in the engine turns this
over: a sprite has no back, and a rule for one kind of sprite would surprise in the others. A test that plays such a sprite in Unreal needs a player
with a camera: without one *Facing* looks from the origin of the world, and the sprites on both sides of it are mirrored.

**Tests.** `--fluid-material` (export, program, refusals), the place test of the Fluid 2D in the three engines (`Tests/FluidMaterialFixtures.cs`: flow to
the four sides, first frame, colour and dye, off and on again by quality tier, two materials, two instances of a group), `compatibility_smoke`. The
sample is *FlameInWind*; `--small-flames` checks that it leans as far to both sides and is not cut off in a gust.
