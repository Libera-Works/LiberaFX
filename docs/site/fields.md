---
layout: bilingual
title: World Fields
lang: en
---

# World Fields

> **Audience:** Effect Artists & Designers — connect effects across the scene with tagged velocity, density, noise, and curve fields.

A **World Field** lets an effect react to other effects and to the game world: sparks that glow near a stream, a crystal that lights up when energy particles reach it, wind that blows smoke and leaves, a hand that pushes plasma aside. Effects find each other by **tags**, not by wiring.

Fields that an effect makes and reads only by itself, such as fluid velocity or a vortex around its own particles, are [Local Fields](local-field.md). A scope's Local Field graph holds the same Primitive, Procedural, Composite, SDF and Derived Field nodes as the World Field graph, without tags, and a **Collect Libera Particles** that collects only the effect's own tagged Point Sets and particles ([Collect this effect's points](local-field.md#local-collect)). Points and lines inside one effect are [Local Topology](local-field.md#local-topology).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## How it works

![World Fields flow: tagged effects, Primitive Fields, and game shapes feed the World Field graph, which named effects read](images/diagrams/world-fields-flow.png)

1. **Tag** what other effects should find. Select a particle (or the effect) and use the **Tags** button, for example `Libera.Trail`. A particle system (**Particle** card on CPU or GPU, Fluid 3D or Direct Draw) is collected only when its **Write to World Field** is on. Tags use dots for parent and child names, such as `Ki.Blue`. It is off by default, so tagging an effect does not publish all of its particles.
2. Open the **World Field** card at the top of the file and choose **Edit Graph**. Add a node that collects tagged things and give the field a **Field name**.
3. In the Effect Graph, read the field by its name with a **World Field** node inside a particle's Spawn or Update.

Every effect reads the world as it was at the start of the frame, so the order in which effects update does not matter.

## Collect and publish

| Node (World Field graph) | Does |
|---|---|
| **Collect Libera Particles** | Collects, each frame, the particles of every effect whose tags match. **Radius** sets how far its influence reaches. **Shape** 1 joins each system's particles into ribbons, like a trail ([example](#glow-near-a-stream)). Where more than 4096 ribbon segments are in reach of one place, such a Field does nothing; the log says so once. Make **Radius** smaller, or set **Max particles** lower. When it leaves particles out because of **Max particles**, the log says so once too. **Remember what comes in** records each particle that came within Radius of the centre (**Offset**): when and in which order; it forgets a particle that has been outside for **Forget after** seconds. |
| **Primitive Field** | Puts a shape Field (sphere, box or capsule) into the world, with your tags, that pushes nearby things. See [Publish a Field](#publish-a-field). |
| **Collect Libera Fields** | Collects the Fields other effects publish whose tags match. **Combine** chooses how several Fields mix: **Add** sums their forces (Influence is the strongest one), **Strongest** keeps only the strongest and **Weakest** only the weakest. The result never depends on which effect published first. |
| **Collect External Shapes** | Collects the shapes the game registers with a **Libera Field Source** (spheres, capsules and boxes, with tags, velocity, a strength and four Channels). **Push** **Out** pushes away from the nearest shape (a negative Strength pulls in); **Around** turns around the shape's up axis. See [Fields from the game](#fields-from-the-game). |
| **Collect Libera Fluids** | Collects the Fluid 2D and Fluid 3D simulations of every effect whose tags match, so their flow can carry particles of other systems. See [Fluids as Fields](#fluids-as-fields). |

**Match** chooses whether any of the tags, all of them, or none of them must match. **Exclude this effect** is on by default. An effect played on its own, such as in the preview, sees only itself, so turn it off to test with your own particles.

### Fields and the owner {#fields-and-owner}

A Field that you place with **Offset** counts from the [effect's origin](large-worlds.md#the-effect-origin), and so do the shapes of the Collide nodes: they do not turn or scale with the owner, nor move with it after the start. In the bundled Field samples the particles therefore do not either, because particles that turned with the owner would leave their Field.

### Fields and Effect nodes {#effect-nodes}

An effect placed with an [Effect node](groups.md#effect-nodes) is an effect of its own for Fields, as if the game played it. The effect around it, two copies of one file and an effect inside a placed effect can all have a Field with the same name, and each reads its own.

They find each other only by tags, like any two effects. **Exclude this effect** therefore leaves out only the effect that the Field belongs to: a Field of the outer effect still collects the tagged particles and Fields of the effects placed in it, and theirs collect the outer effect's. To leave them out, use tags:

* give the particles that should be collected a tag that the placed effect does not use, and collect that tag;
* or set **Match** so that the placed effect's tag must not match.

<a id="dependencies"></a>
### Who reads what: Dependencies

Tags connect effects without wires, so LIBERA FX keeps a project-wide list of who publishes and who reads each tag. It covers every effect in the folders of the effects you have open and the group library folder, including files you have not opened; an open effect counts as you are editing it.

**Graph problems** warns, on the Collect node, when:

- no effect in the project publishes the tag it reads (it stays empty until one does);
- the tag is published, but only as another kind (for example a Field, while the node collects fluids);
- a published tag is one letter away from the one it reads (**Did you mean Embers?**).

Two effects that read each other are fine: each reads the other's previous frame, so the order they run in never changes the result. The checks never stop an export; the export status repeats the warnings of the exported effect.

**Edit > Dependencies…** lists what the active effect depends on (effects it plays, assets, the tags it reads and which effects publish them) and what depends on it (effects that play it, and who reads what it publishes). If a file could not be read, the window says the list is incomplete. An exported package carries the same list, so an engine can tell which effects and tags it needs (see [Custom engines](custom-engine.md#dependencies)).

## Publish a Field

**Primitive Field** pushes what reads it: particles that add Force to Velocity, other effects, and (optionally) rigid bodies in the game.

| Setting | Does |
|---|---|
| **Shape** | **Point** (a sphere of Radius), **Box** of **Half size**, or **Capsule** (a segment along the effect's Y, half length = Half size Y). Box and capsule lie along the effect's axes and do not turn with the owner. |
| **Radius**, **Strength** | The push is **Strength** at the core (the point, or inside the box) and falls to 0 at **Radius** outside it. A negative Strength pushes the other way. |
| **Push** | **Pull in** draws things to the center, **Wind** blows along **Direction**, **Swirl** turns around Direction. |
| **Time** | **Always**; **Burst** lasts **Duration** seconds; **Fade** weakens from Strength to 0 over Duration. Time counts from the effect's start, and an effect that only publishes stays alive while its Field does. |
| **Also push engine physics** | Rigid bodies within reach are pushed too. A burst is one push (a change of velocity); otherwise an acceleration, the same at every frame rate. The push gets weaker in a straight line from the middle of the Field to its edge, and the weight of the body does not matter. |
| **Linger** | Seconds the push stays in the air after the Field weakens or ends (0 off). See below. |
| **Offset** | Moves the core from the effect's origin. |
| **Shell** | Metres. Pushes only in a band this thick at the outer edge of the reach, strongest in its middle, like a shock wave (0 = the whole reach). |
| **Growth** | Metres a second the Radius grows (negative shrinks it; at 0 the Field is gone). |
| **Delay** | Seconds before the Field starts; Time, Growth and Duration count from then. An effect whose Field still waits does not end as idle. |

Example: an explosion is a Point with a negative Strength, Time **Burst** and engine physics on; a gust is a Box with Push **Wind** and Time **Fade**.

**Implode, then explode** (sample **FieldExplosion**): one Point pulls in with Time **Burst** for 0.6 s; a second Point with a negative Strength, **Delay** 0.6, **Growth** 12, **Shell** 1.5 and Time **Fade** sends a shock wave out after it.

Settings that do nothing for the current choice are greyed out: Half size needs Box or Capsule, Direction needs a Push other than Pull in, and Duration needs a Time other than Always.

**Lingering wind.** With **Linger**, the push also fills the world's shared wind grid while the Field blows. After the Field weakens or ends, the push stays in each cell, fades and spreads to the neighbouring cells: after Linger seconds about a third of it is left, after three times as long about a twentieth. It also fades while no effect plays, and stands still while the game is paused. It is gone when the game goes to another scene or level. An effect that starts in lingering wind is pushed by it, so the same seed can move differently. Collect Libera Fields adds this lingering push of matching tags to **Force**, on CPU and GPU particles, and Libera Field Receivers feel it too. The grid has 1 m cells, so it suits large, soft motion such as the wake of a car. A Field stands where its effect started and does not follow the owner, so for a wake the car starts a short effect every few metres. A Field that reaches at most 15 m to every side always lingers: **Radius** for a Point, **Radius** + **Half size** for a Box or a Capsule. A much larger one leaves no wind behind; the exact limit is 32,768 cells, so a long and thin Field may reach further. The card and **Graph problems** say when a Field is too large for its Linger, and what to do. When **Growth** makes it too large while it plays, the engine's log says it once. An effect feels the lingering wind around its place: at least 20 m to every side, and all of it when the wind with those tags fits into a box of 64 m and 65,536 cells.

## Fluids as Fields

A Fluid 2D or Fluid 3D joins the World Field when its **Write to World Field** is on; choose its tags with the **Tags** button on the fluid node. A **Collect Libera Fluids** Field with matching tags then reads the fluid's flow:

| Output | With Collect Libera Fluids |
|---|---|
| **Velocity** | The fluid's velocity there (m/s), in effect axes. |
| **Force** | Velocity × **Strength**. Add it to a particle's Velocity to let the fluid carry it. |
| **Influence** | The fluid's density there, up to 1. |
| **Density** | The same density, not cut at 1. For every other kind of Field it is the Influence. |
| **Temperature** | How hot the fluid is there (a fire; 0 for smoke, water and every other kind of Field). |
| **Inside**, **Count** | 1 inside a fluid's box; how many fluids contain the point. |

Overlapping fluids add their velocities and temperatures. **Max fluids** (1 to 8, default 4) limits how many fluids one Field reads. How thick a Fluid 2D is around its plane is its setting **Depth as a Field**: 0 means that it is read at any distance.

GPU particles read the fluid on the GPU: this frame's flow when the fluid is in their own effect, that of the frame before when it is in another. For CPU particles the fluid is read back, 2 to 3 frames late (when nothing on the CPU reads a fluid, no readback happens). To read a fluid of the same effect, turn off **Exclude this effect** (on by default). The editor preview does not hand fluids to the World Field, so the Field is empty there; play the effect in an engine. Sample **FieldFluidCarry**.

**A fluid of the same effect needs no tags.** The card of a Fluid 2D or Fluid 3D is a Field itself: wire its **Field** output into a Composite Field of the same Local Field graph, or choose the fluid by its name in a World Field node. The outputs are those of the table above, and **Strength** on the card scales Force. A particle in the fluid's scope or in a scope below it reads it. In a Spawnable Group each instance reads the fluid of its own instance. Nothing is calculated, copied or read back for a fluid that nobody reads. When something on the CPU reads it, the card says how many frames late it is and how many bytes a frame that costs.

## Field kinds: combine, formulas, lines, moving air and particles

Besides collecting and publishing, the World Field graph can build Fields of its own. These are read only by the effect that has them (they carry no tags), with the same **World Field** outputs.

| Node | Does |
|---|---|
| **Composite Field** | Combines the Fields wired to **A** and **B** (wire a Field node's output into them). Drop a third Field and more on the same card, and they join in the same way (**C**, **D** …). **Add** sums the forces; **Multiply** masks A by B's Influence; **Blend** mixes A to B by **Blend**, or by the Influence of the Field wired to **Weight**. **By** takes the Density or the Temperature instead of the Influence there; **Max** / **Min** keep the one with the stronger / weaker Influence. **Blend** takes only A and B. For another Operation, wire a Composite into the next Composite's A (at most 9 Fields in a chain). |
| **Carry Field** | Another Field, moved along by a flow: see [A Field carried by a fluid](#carry-field). |
| **Procedural Field** | A formula of the position, with no edge. **Noise**: curl noise (it swirls without piling up), with **Frequency**, **Octaves**, **Flow speed** and **Seed** (wire a Random Int into it for [another pattern at each play](time-and-determinism.md#seeds)); its Influence is a 0–1 noise. **Gradient**: 0 at **Offset** to 1 at Offset + **End**, pushing along End. **Radial**: pushes out from Offset, fading to 0 at **Radius** by the **Falloff** power. |
| **Derived Field** | A Field read from lines the effect already has: a CPU particle system's particles joined in birth order (**Ribbon**), a topology's lines (**Topology**), or a curve Point Set (**Curve**: a Procedural Spline or an Engine Spline). It gives Distance, Direction, Along and Tangent of the nearest line within **Radius**, and a **Force** that pulls toward it (Direction × Strength × Influence). From a curve, **Flow** pushes along the line (Tangent × Flow) and **Swirl** turns around it ((Tangent × Direction) × Swirl). It reads at most 4,096 points: for Trails, particles × points per trail × the **Pieces per link** of an [Interpolate](particle-topology.md#interpolate). More are left out and counted (`fieldTruncations`), and the log says once how many. |
| **Line Velocity Field** | How fast the lines of a topology move: the **Velocity** of the nearest place on them within **Radius**, and **Force** = Velocity × Strength. A Trail keeps the velocity its head had when it laid each point; the points of other lines give their velocity now. It does not pull and does not fade: [combine it](#carried-by-a-ribbon) with a Derived Field of the same topology. |
| **Simulation Field** | Air that moves on its own: a grid of cells (**Half size** around **Offset**, **Cell size**) pushed every frame by the Field wired to **Source**. The air is carried along by itself, spreads by **Diffusion** and fades over **Decay** seconds. **Fluid** keeps it from piling up, so a push rolls up into swirls and vortex rings. Readers get **Velocity**, and **Force** = Velocity × Strength. |
| **Particle Field** | A Field made from one particle system's particles. **Particle system** names a CPU or GPU particle system of the same scope (the root for the World Field graph). Every frame its particles are gathered into a grid (**Half size** around **Offset**, **Cell size**; at most 64 cells along an axis, 32768 in all, 65536 particles). **Gather Density**: Force pushes away from crowded cells. **Gather Velocity**: Velocity is the particles' mean velocity and Force = Velocity × Strength. **Gather Attribute**: the mean of a custom attribute (**Attribute** is its name; of a Vector 4 or Color the first three values). Influence = particles in the cell ÷ **Full density** (at most 1). A CPU system is read as of the frame start (1 frame late, also when a system reads its own Field); a GPU system is gathered on the GPU and read back (2–3 frames late, shown on the node with the bytes a frame). CPU and GPU gather the same grid bit for bit. |

A **Primitive Field** is also a Field of the effect: wire its output into a Composite, or read it with a World Field node, without tags.

Typical uses:

- **Turbulence inside a ball**: Noise × a Primitive sphere (Multiply), then + the same sphere (Add) to pull strays back. Sample **FieldNoiseSphere**.
- **A puff of air**: a Gradient push × a short-lived Primitive sphere (Time **Burst**) as the Source of a Fluid Simulation Field. Sample **FieldVortexPuff**.
- **Smoke that swirls into a hole and is blown away**: four simple Fields added together, one of them delayed. See [How it is made](#smoke-swirl).
- <span id="glow-near-a-stream"></span>**Sparks that glow near a stream of particles**: tag the stream's **Particle** card `Libera.Trail`. In the World Field graph, add **Collect Libera Particles** with the same tag, **Shape** 1, **Radius** 0.8 and **Exclude this effect** off. In the sparks' Update, a **World Field** node reads it; multiply their brightness by **Influence**.
- **Things that cling to lines**: a Derived Field from a topology. Sample **CpuPointSetTopology** (the ball).
- **Particles that react to a ribbon**: a Derived Field from a ribbon's Trail, read by other particles. Sample **GpuRibbonDust**.
- **Particles carried by a ribbon, further when it is faster**: a Line Velocity Field × a Derived Field of the same Trail. Sample **GpuRibbonDust**; see [How it is made](#carried-by-a-ribbon).
- **A wind tunnel along a path**: a Derived Field from a curve, with Flow and Swirl; see [Use a curve](point-sets.md#use-a-curve).
- **Particles that stir the air**: a Particle Field of one system's velocity, read by another system. Sample **FieldParticleVortex**.
- **Keep a crowd apart**: a Particle Field of the system's own Density, read by the same system.

### A Field carried by a fluid {#carry-field}

A Composite Field adds and masks values at one place. A **Carry Field** changes the place: it looks at its **Field** where the **Flow** has come from. A Noise carried by a smoke fluid swirls with the smoke instead of standing still in it.

1. Put a **Fluid 3D** and a **Procedural Field** (Noise) in the Local Field graph.
2. Add a **Carry Field**. Wire the Noise into **Field** and the fluid's **Field** output into **Flow**.
3. Read the Carry Field with a World Field node, or wire it into the **A** of a Composite Field. To keep only the part inside the smoke, use **Multiply** with the fluid as **B** and **By** set to **Density**.

![Three pictures of the same smoke: a Noise that stands still, the same Noise carried by the smoke, and the carried Noise times the density of the smoke](images/carried-noise.png)

*Left: the Noise alone. Middle: carried by the smoke. Right: carried, times the density of the smoke.*

**Seconds** is how far back the flow is followed (first value 0.25). Then the reading starts again; two readings are mixed, half a turn apart, so nobody sees that. When the result looks like torn threads, make Seconds smaller.

- Flow must be a Field that has a Velocity: a fluid, Collect Libera Fluids, a Simulation Field, a Particle Field, a Line Velocity Field or Collect External Shapes.
- Each new reading takes another part of a **Noise**, so its pattern moves on and does not come back. Any other Field has a fixed place: a carried Sphere or Gradient is pulled out along the flow and pulses softly, two times in each span of Seconds.
- Look closely at a carried Noise and its brightness still moves a little, 4 times a second with the first value of Seconds. For a very even look use a mask, as on the right, or a smaller **Strength**.
- A Carry Field stores nothing. A loop or a jump in time gives the same picture.
- It counts as one of the 8 steps of a chain, and one chain holds at most one. Everything before it in the chain is read twice, so put the costly parts that need no moving behind it.

### What Composite Field does with Velocity {#composite-velocity}

| Operation | Velocity of the result |
|---|---|
| **Add** | A's Velocity + B's Velocity. |
| **Multiply (mask)** | A's Velocity × B's **Influence**. B's own Velocity is not used. |
| **Blend** | From A's Velocity to B's, by **Blend** or the Influence of the Field wired to **Weight**. |
| **Max** / **Min** | The Velocity of whichever Field has the stronger / weaker Influence. |

Force follows the same rules. Only some Fields have a Velocity: Line Velocity, Simulation, Particle (**Gather Velocity**), Collect Libera Fluids and Collect External Shapes. The Velocity of the others is 0, so in an **Add** they change only the Force.

<a id="carried-by-a-ribbon"></a>
### How it is made: dust carried along by a ribbon

1. Give the particles that draw the ribbon a **Trail** in their Topology graph, and name its output, for example `Ribbons`. They must be CPU particles.
2. In the World Field graph, add a **Derived Field** (From **Topology**, `Ribbons`) and name it `Near`. Its Influence is 1 on the line and 0 at the Radius.
3. Add a **Line Velocity Field** with the same topology and the same Radius.
4. Wire the Line Velocity Field into **A** and `Near` into **B** of a **Composite Field** set to **Multiply**. Name it `Carry`.
5. In the Update of the dust, read the **Velocity** of `Carry` and add Velocity × Step Delta × a number to the particle's Velocity. Follow it with **Drag**, so the dust slows down again when the ribbon has passed.

A fast ribbon now carries the dust further than a slow one. How long the effect lasts behind the head is set by the Trail's **Length (seconds)** and **Points per trail**.

The movement of the whole effect does not count, only that of the line's points inside it. A jump of a head (a teleport) gives no velocity. Both Fields see the lines of the frame before. Lines made by GPU particles cannot be read; GPU particles can read the Field.

<a id="smoke-swirl"></a>
### How it is made: smoke that swirls, then clears

![FieldSmokeSwirl in Godot at 1.0, 2.6 and 3.3 seconds: toon smoke turns into a dark hole, then a ring of force opens it from the middle and pushes it outward](images/field-smoke-swirl.png)

In the sample **FieldSmokeSwirl** the smoke has no motion of its own. Four Fields push it, and each does one simple thing:

[![The World Field graph of FieldSmokeSwirl: four Fields on top, added two at a time into Flow](images/editor/field-smoke-swirl-en.png)](images/editor/field-smoke-swirl-en.png)

| Field | Does | Settings that matter |
|---|---|---|
| **Pull** | Draws the smoke toward the hole until 2.5 s. | Primitive Field; Push **Pull in**, Time **Burst**, Duration 2.5 |
| **Swirl** | Turns it around the hole until 2.5 s. | The same, with Push **Swirl** around Y and more Strength than Pull |
| **Curl** | Frays the even circle into arms and gaps, all the time. | Procedural Field; **Noise** |
| **Push** | Clears the smoke from the middle outward at 2.5 s. | Primitive Field; a negative Strength, **Delay** 2.5, **Growth** and **Shell** for a ring that runs outward |

1. Add the four Fields in the World Field graph. Give each a **Field name**.
2. Add them with **Composite Field** (Operation **Add**) and name the result `Flow`. Drop all four on the one card. The sample uses three cards, one after the other, to show each sum.
3. In the particles' Update, add **World Field**, choose `Flow`, and add Force × Step Delta to the velocity. **Drag** after it keeps the smoke from running away.

The particles read only `Flow`, so you can add, remove or retime a force without opening them. Try it: set Push's Delay to 1, or Swirl's Direction to (0, -1, 0).

The smoke plays on the CPU: up to about 1,500 particles.

**Baking a Simulation Field.** Select the node and press **Bake** in Node Properties. The editor runs the effect from 0 s at 1/60 s steps for **Bake Seconds**, records the grid **Bake Frames per Second** times a second (1–60, a divisor of 60), stores it in the node and turns **Play Baked** on. While Play Baked is on the field plays the recording (blending between frames; after the last frame it holds it, or starts over with **Bake Loops**) instead of simulating: no simulation cost, and the same result on every engine. Something in the effect must read the field while baking. Node Properties says when the bake is out of date (the graph or the bake settings changed since); press Bake again. **Clear Bake** removes the data and plays live again. Turning Play Baked off keeps the data but plays live. You can also bake from the command line ([Batch conversion](batch-conversion.md)).

## Read a field in particles

In a **Particle** card (CPU or GPU), add **World Field** to Spawn or Update and choose the field. Its inputs:

| Input | Meaning |
|---|---|
| **Position** | Reads the Field at this place instead of at the particle. |
| **Enabled** | While it is off, the particle does not search the Field, so it costs almost nothing. The outputs are those of a place with nothing near: Influence, Force and the others are 0, and Distance is the Field's Radius. |

A World Field node searches its Field once, however many outputs you wire. To read several outputs of one Field at one place, use one node. Its outputs:

| Output | Meaning |
|---|---|
| **Influence** | 1 at the nearest source, falling to 0 at Radius. Multiply it into color or size for a glow. |
| **Inside** | 1 within Radius, otherwise 0. |
| **Distance**, **Direction**, **Nearest Point** | Where the nearest source is. |
| **Count** | How many sources are within Radius. |
| **Force** | The combined push of the collected Fields (and the lingering wind). Add it to Velocity to push particles. |
| **Velocity** | With Collect External Shapes: the velocity of the nearest shape, for example to let a hand drag particles along. With a Simulation Field: the air's velocity there. With Collect Libera Fluids: the fluid's velocity there. With a Line Velocity Field, of the nearest place on the lines. |
| **Channels** | With Collect External Shapes: the four values the game set on the nearest shape (a Vector4, for example a charge or a team colour). |
| **Along**, **Tangent** | With a ribbon-shaped field: 0 to 1 along the ribbon, and its direction. |
| **Captured**, **Time Since Captured**, **Capture Order** | With a field that remembers: whether the nearest particle was captured, how long ago, and its place in the order (0 first). |

A Field can push a Fluid 2D or Fluid 3D (**Pushed by**); see [Particles on the GPU](gpu-particles.md), [Fluid](fluid.md#push-the-fluid-with-world-fields-wind).

## Surfaces: SDF Field

An **SDF Field** is the signed distance to a surface: particles can stick to it, flow along it, bounce off it or test whether they are inside. Add it in the World Field graph and give it a **Field name**.

- **Source — Shapes:** chain **SDF Shape** nodes through **Previous** and wire the last one into **Shapes**. Each shape is a **Sphere** (Size X = radius), **Box** (Size = half size), **Capsule** (X = radius, Y = half length along Y), **Torus** (X = ring radius, Y = tube radius) or **Plane** (the XZ plane facing +Y), with a **Centre** and **Rotation** (degrees). The first shape starts the surface; each next one folds in by **Operation**: Union, Subtract, Intersect, or their Smooth versions, which blend over **Smooth** metres.
- **A Point Set as a shape:** set the SDF Shape to **Point Set** and name a [Point Set](point-sets.md) of this effect: a Procedural Model, a model file, a curve. It works with the other shapes, so you can cut a ball out of it. The distances are made when the effect is converted. **Centre** and **Rotation** still move it while the effect plays. **Thickness** is for what has no inside, such as a flat sheet or a line. **Cells** says how fine the grid is along its longest side; 0 chooses it for you. The shape itself must stand still: one that bends over time, a model of the engine and points from the game are refused, and the message says what to use instead.
- **Source — Baked:** press **Bake** in Node Properties. The editor bakes the shapes, or the OBJ, PLY, glTF or FBX file named in **Bake from mesh file** (relative to the saved project), into a distance grid of **Bake resolution** cells along its longest side (at most 64) and switches Source to Baked. The grid covers the shapes plus Radius; outside it, the distance keeps growing correctly. The status line says when the shapes, the mesh or the settings changed since. **Up in the file**, **Front in the file**, **Metres for one unit** and **Mirror left and right** place the file as on a [Point File](point-sets.md#point-files) card: with the same settings the surface lies on the points of that card. An FBX says its axes and its unit, and naming it fills these settings in. You can also bake from the command line ([Batch conversion](batch-conversion.md)).
- **Force mode:** **Repel** pushes out of the surface within **Radius**; **Attract** pulls toward the surface and holds particles **Hover** metres outside it; **Flow** moves them along the surface (the **Flow direction** pressed onto it); **None** only answers questions.

Readers get, everywhere: **Distance** (negative inside), **Inside**, **Direction** (the outward normal) and **Nearest Point** (the closest surface point). **Influence** is 1 inside and fades to 0 at Radius outside. **Offset**, the Draw Matrix and the Owner Matrix move the surface with the effect.

In Spawn or Update on CPU or GPU, **Collide Field** also works on an SDF Field, outputting **Position**, **Velocity** and **Hit**, like Scene Depth below but for the whole surface, on screen or not.

## Collide with the scene (Scene Depth)

**Scene Depth** (World Field graph) is a field made from the depth of what the camera sees, so GPU particles can hit the floor, walls and characters on screen. Give it a **Field name**. **Thickness** is how far behind a surface still counts as inside it; anything deeper is treated as being behind the object, not in it. **Collide** also catches a particle that was in front of the surface one step before, so fast particles do not fall through when a frame takes long.

In Spawn or Update:

- **Collide Field** (CPU or GPU; or **Collide Scene Depth** on CPU) bounces a particle that hit the scene back onto the surface. Choose the Scene Depth field by name and wire the moved position, velocity and settings (Radius or **Radius from Size**, Bounce, Friction); read back **Position**, **Velocity** and **Hit** (`1` when it touched). See [Radius from the size](cpu-particles.md#radius-from-the-size).
- **World Field** on the Scene Depth field reads **Distance** (height above the surface along the view), **Inside**, **Direction** (the surface normal) and **Nearest Point** (the surface point).

Limits:

- Only what is on screen collides. Particles outside the view, or behind something closer to the camera, do not.
- The depth is the previous frame's, as each step reads the depth captured after the last frame's base pass.
- **World Field** reads Scene Depth on the GPU only (**Collide Field** and **Collide Scene Depth** handle scene collisions on CPU or GPU).

Each engine captures scene depth automatically for the main view. For custom cameras or render-pass details, see [SDK and runtime reference](engine-integration.md).

## Fields from the game

The game talks to World Fields through two components (Unreal and Unity) or nodes (Godot): **Libera Field Source** (puts a sphere, capsule, or box shape with **Tags** into the world for **Collect External Shapes**) and **Libera Field Receiver** (reads published Fields matching **Tags** and optionally pushes an attached rigid body by Force × **Force Scale**; set Force Scale to 0 to only read). Fields with **Also push engine physics** push every rigid body within reach, with no Receiver needed. For component classes and query APIs, see [SDK and runtime reference](engine-integration.md).

### Actor Field: characters that push effects

A Field Source on a character makes it an *Actor Field*: effects react to the character the way they react to Fields.

- **Bones**: list bones (Unreal: bones or sockets of the component it is attached to; Unity: Transforms; Godot: bones of a Skeleton3D, by default the nearest parent one). The source then puts one shape at each bone, every frame, for example one per hand. With no bones it uses its own transform.
- **Strength** multiplies the Strength of every Collect External Shapes that reads it, so the game can charge or calm a hand (0 still answers Distance, Velocity and Channels).
- **Channels** are four numbers the game sets; effects read them from the nearest shape through the World Field **Channels** output.
- **Ignored effects**: effects that do not see this source, for example the player's own aura. Other effects still do.
- **Enabled** off (Unity: the component's enabled box) removes the shapes until it is on again.
- On the effect side, **Push** chooses **Out** (away from the shape; a negative Strength pulls in) or **Around** (turns around the shape's up axis, like a vortex, so particles circle a character; with a positive Strength they turn clockwise seen from above). Pair it with a **Spring** to the particle's Home (see [Particle goals](particle-goals.md#spring-back-home)) to bring the particles back when the character leaves.

CPU and GPU particles read the same values. A Local Field does not collect external shapes; use the World Field graph.

## Build lines from a field

The **World Topology** card builds points and lines from what a World Field collected, for example the particles a field remembered, and a Ribbon renderer can draw them. A field gives the particles as they were at the start of the frame, so such a line ends where a fast particle was one frame before. For the particles of one system in the same effect, use its own Topology Graph: those lines are never late. `AkiraField.lfxproj` shows lines from a field that remembers, `FieldPlasmaBall.lfxproj` lines from the particles themselves. See [Topology](particle-topology.md).

### One effect draws the trails of many {#shared-trail}

Arrows, sparks and bullets can come from many effects, and one effect draws all their trails. A trail then runs out to its end, also when the effect of its arrow is already gone.

In each effect that flies:

1. Select its **Particle** card, turn on **Write to World Field** and give it a tag, for example `Libera.Arrow`. The particle runs on the CPU.

In the effect that draws, place it once in the level and leave it there:

1. In the **World Field** graph add **Collect Libera Particles** with the same tag and a **Field name**, for example `Arrows`. Turn on **Remember what comes in**, set **Forget after** to 0, and make **Radius** as large as the place where the arrows fly.
2. In the **World Topology** graph make **Source** (`Arrows`) → **Trail** → **Topology Output** (`Trails`). **Length (seconds)** of the Trail says how long a trail is.
3. In the Effect Graph add a **Particle** card with a Rate and a Burst of 0 (Fields run with the CPU particles), and a Direct Draw with a **Direct Ribbon Renderer** that draws `Trails`.
4. Click empty space in the Effect Graph and turn off **End automatically when idle**.

Each trail has the colour of its particle, from 0 to 1. The width is that of the ribbon, not the size of the particle. Particles that run on the GPU can be collected too, but they come some frames late and white. An effect that nobody collects costs nothing more.

## Samples

- `FieldFluidCarry.lfxproj`: a Fluid 3D smoke writes to the World Field as `Libera.Smoke`. **Wind** (Collect Libera Fluids, this effect included) reads its flow, and the CPU dust reads Wind as a force, so it rises and swirls with the smoke. Play it in an engine.
- `FieldExplosion.lfxproj`: **Gather** pulls the embers into the middle for 0.6 s (Time **Burst**). Then **Blast** (Delay 0.6, Growth 12, Shell 1.5, Time **Fade**) throws them out as a growing shell, pushes the game's rigid bodies as it passes them, and lingers for 1.5 s. The embers read every `Libera.Wind` Field through **Air**, so they keep drifting after the blast.
- `FieldActorSwarm.lfxproj`: three swarms react to a **Libera Field Source** tagged `Libera.Player`: **Scatter** (Push Out) flees, **Gather** (Push Out, negative Strength) comes closer and **Circle** (Push Around) wraps around the player. A Spring to Home brings every swarm back when the player leaves; the source's Channels x brightens them. The preview has no player.
- `CpuDriftHome.lfxproj`: a swarm drifts for ever on curl noise while each particle's Home moves with the same drift; a Blast scatters it at 2 s and it rejoins the flow, not its birth place ([Move Home with the flow](particle-goals.md#moving-home)).
- `FieldPlasmaBall.lfxproj`: sparks run over a glass ball and the Topology Graph of the sparks draws a filament from the center to each (**Radial**). **Interpolate** gives each filament points along its way, and the ribbon's Render Graph moves them with **Curl Noise** that is 0 at both ends, so the filaments wander and still end in the sparks. Put a **Libera Field Source** tagged `Libera.Hand` on the player's hand: **Collect External Shapes** with a negative Push strength pulls the sparks and filaments toward it. The preview has no hand.
- `FieldParticleVortex.lfxproj`: **Spin** turns the blue **Swarm** around +Y; **Stream** is a Particle Field of the Swarm's velocity, and the orange **Dust** reads only Stream, so it turns with the sparks near it and lies still where none pass. Both are drawn longer the faster they fly: what turns is a streak, what rests is a dot.
- `FieldParentExplosion.lfxproj`: **Wake**, a Local Particle Field of the root's **Blast** sparks, is read by the **Debris** of the Spawnable Group: this ring of dust is swept out where the sparks of the parent's explosion fly past.
- `FieldNoiseSphere.lfxproj`: **Swirl** = (**Noise** × **Bounds**) + **Bounds**: curl noise only inside a 3.5 m Primitive sphere, which also pulls strays back.
- `FieldVortexPuff.lfxproj`: **Jet** × **Nozzle** (a sphere that lasts 0.4 s) pushes **Air**, a Fluid Simulation Field, so the smoke rolls up into a vortex ring that travels along +X.
- `FieldSmokeSwirl.lfxproj`: **Flow** = **Pull** + **Swirl** + **Curl** + **Push**. Toon smoke turns into a hole, and at 2.5 s Push, a ring that grows from the middle, clears it away ([how it is made](#smoke-swirl)).
- `CpuPointSetTopology.lfxproj`: **Pull**, a Derived Field from the topology **Web**, gathers the dust onto the lines of the ball. The Field **Seeds** remembers the points of the ring ([Point Sets](point-sets.md)).
- `GpuRibbonDust.lfxproj`: a bundle of ribbons flies through 70,000 GPU particles. **Near**, a Derived Field from the ribbons' Trails, tells each particle how close a ribbon is: its **Influence** raises the particle's own attribute *Heat*, which turns it gold and cools down again, and **Carry** (a Line Velocity Field × Near) drags the dust along, further where the ribbons are faster. Fewer trail points and fewer **Pieces per link** in its Interpolate make the Field cheaper.

  ![Glowing ribbons fly through blue dust, and the dust near them glows gold](images/ribbon-dust.png)

- `GpuRibbonSleeve.lfxproj`: the same ribbons and dust with another look. Each ribbon is thin and wears a sleeve of glowing grains. The heads have a second Trail, `Fresh`, that is half a second long and is not drawn. The Fields **Sleeve** and **Carry** read only this one, so the dust glows and moves beside the front of a ribbon, not along all of it. Each grain is pulled with its own strength, so the sleeve frays behind the front.

  ![Four moments of GpuRibbonSleeve: thin glowing ribbons fly through blue dust, each inside a sleeve of glowing grains](images/ribbon-sleeve.jpg)

- `FluidSmoke.lfxproj`: **Breeze** blows along +X and the smoke reads every `Libera.Wind` Field through **Air** (**Pushed by** on its card), so it leans to the right. Wind other effects leave behind (**Linger**) blows it too.

Open one with **File → Open** from `Assets/Samples` in the editor package, then open its World Field card.
