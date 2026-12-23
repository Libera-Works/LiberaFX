---
title: GPU Particle Authoring
---

[Home](index.md) · [Editor reference](editor-reference.md) · [Built-in nodes](node-reference.md)

# GPU Particle Authoring

> **Audience:** Effect Artists & Designers — simulate high-count particles on the GPU with emitter shapes, noise, easing, and fields.

Use **GPU Particle** for large particle fields. Double-click it to open its Flow, which follows the same order as CPU Particle: **Emission → Spawn → Update → Topology → Renderers**.

- **Emission**: the graph shared with CPU Particle. See [Emission](cpu-particles.md#emission-host-graph).
- **Spawn / Update**: kernels that calculate each particle's values. Inside a kernel, **Particle Stage Input** gives each particle's values and **Emitter State Input** gives `DeltaTime`, `Time`, the emitter position and matrix. Add math and **Ease** (31 curves) with node search (`Space`, or right-click **Add GPU node…**). Unconnected inputs use their default values.
- **Topology**: lists the particle's ◆ topologies. **Edit Graph** opens its [Topology Graph](particle-topology.md), where Trail, Chain or Radial join the particles.
- **Renderers**: **+ Add Renderer** adds a **GPU Sprite Renderer**, a **GPU Model Renderer**, a **GPU Metaball Renderer**, a **GPU Ribbon Renderer** or a **GPU Decal Renderer** ([Decal renderer](decal-renderer.md#gpu-particles)), the same choices as CPU Particle. **Edit Graph** on a Sprite, Model or Metaball card opens its [Render Graph](render-graph.md). Each renderer card has its own pins on the GPU Particle, named *renderer: Material* (and *renderer: Model* for a Model card), as on a CPU Particle. Every Material pin takes an Engine Material or a Procedural Material, and the Model pin an Engine Model or a Procedural Model; cards hold no material, model or texture settings of their own, and textures reach them only through the material. What each card does with each kind is in [GPU renderers and materials](#gpu-renderers-and-materials). An Engine Material's inputs wired to graph values update every frame. A Model or Metaball card's **Model and materials** button selects the renderer so you can pick its settings in the Inspector; for Model, the Render Graph color reaches the material as per-instance custom data, while Metaball blends particle colors into vertex colors on the generated surface. Select a Ribbon card's **Inspector** button and pick its ◆ topology; it starts with none. A ribbon of GPU particles needs a Particle capacity of 1 to 65,536; for a Trail, capacity × trail points must be at most 2,097,152, and Spatial, Shortest Path, Neighbor Propagation and Custom Topology allow a capacity of up to 8,192.
- **Targets**: renderer cards sit under Target cards, as in CPU Particle: **Target: Framebuffer** first (removable; with no targets nothing is drawn), then each Render Texture slot in use. **+ Add Target** adds renderers under the Framebuffer or a slot such as **Distortion**; each Target card's **+ Add Renderer** offers Sprite, Model, Metaball and Ribbon under any Target, and Decal only under the Framebuffer. See [Render Target](render-targets.md).

The Flow also starts with a **Local Field** card that lists the fields this particle can read; see [Local Field](local-field.md).

On the main graph, **GPU Particle** has these pins: **Emitter Position (default)**, **Emitter Matrix** (moves the Spawn position shape), **Draw Matrix** (places the drawn particles), and a *renderer: Material* pin (plus *renderer: Model* for a Model Renderer) for each renderer card. Unconnected matrices are the world origin; wire **Owner Matrix** to follow the object that plays the effect (see [Place the effect in the world](authoring.md#world-placement)). Turn on **Write to World Field** in its Inspector to let other effects' World Field graphs collect these particles. No custom shader is required for the effect.

[![GPU Particle Flow ending with a GPU Sprite Renderer and a Ribbon drawing ◆ Trail](images/editor/gpu-flow-en.png)](images/editor/gpu-flow-en.png)

The outer graph controls effect timing and Signals; GPU kernels calculate particle values. For grid-based smoke, water or fire, use a [Fluid](fluid.md). See [GPU terms](glossary.md#gpu) for definitions.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Try the bundled samples

These are editable starting points; none of them needs an imported image. Connect an engine preview as described in the [production workflow](production-workflow.md) to see them run; compiling alone does not show the result.

| Sample in `Assets/Samples` | What it demonstrates |
| --- | --- |
| `GpuCurlTurbulence.lfxproj` | A small blue particle cloud following Curl Noise, with Turbulence changing its speed. Start here. |
| `GpuFluidVelocity.lfxproj` | Particles sampling a Fluid2D smoke solver's velocity output. |
| `GpuCurl100k.lfxproj` | The larger Curl Noise example: capacity 100,000 and 12,500 particles per second. Increase load only after checking your target GPU. |
| `GpuCollideDebris.lfxproj` | Debris bouncing on the ground and off a crate with **Collide Shape**, without a Field. |
| `GpuCollideSplash.lfxproj` | GPU rain: a drop's **Hit** fires **Emit Event** and ends the drop; CPU splashes start at the hits ([Events](#gpu-events)). |
| `GpuFireworks.lfxproj` | A willow: GPU rockets die and each death spawns 96 GPU stars there, with no CPU in between; a GPU Ribbon Renderer draws their trails ([Events](#gpu-events)). |

### Curl and turbulence: follow a moving field

This sample creates a blue cloud drifting along swirling paths. **Curl Noise**
provides the direction, and **Turbulence** varies the speed across space and
time. It does not use a fluid simulation.

1. Use **File → Open** to open `Assets/Samples/GpuCurlTurbulence.lfxproj`,
   then **Save As** to save a working copy. Double-click `GpuCurlTurbulence`.
2. The Flow has **Spawn**, **Update** and a **GPU Sprite Renderer** for the initial
   settings, the motion while alive and the appearance. **Particle capacity** is `4096`
   and `240` particles are born per second. Blue particles start inside a sphere
   of radius `1.5`.
3. Connect the preview, set FPS to `60` and the range to `0–1200`, then play.
   You should see a drifting blue cloud that fills in gradually. Capacity is
   a limit, not the number of immediately visible particles; allow time for
   emission and the one-second fade-in.
4. Open **Spawn → Edit Graph** and select **Kernel Graph**. Find the
   `Constant : Float` connected to **Stage Output → Lifetime** and change its
   value from `12` to `6` (on the node or in the Inspector). Lifetime is set when a particle is born,
   so restart from the beginning to compare. Similarly, select the
   `Constant : Float2` written to `Size` and change `0.025, 0.025` to
   `0.05, 0.05` to make newly spawned particles larger.
5. Return with **Flow**, then choose **Update → Edit Graph**. If the graph is
   crowded, use **Frame all** and pan or zoom. Follow the output of
   `Curl Noise : Float3` to input A of `Mul : Float3`. Select the
   `Constant : Float` connected to that Mul's B and change it from `1.2` to `0.5`. The swirling motion
   should become gentler. A separate upward movement is still added, so
   particles will not stop.
6. In the same Update graph, find the `Mul : Float` connected to the output of
   `Turbulence : Float`. Select the `Constant : Float` connected to that Mul's
   A and change it from `0.65` to `0`. This reduces the
   speed variation from turbulence, and also lowers the overall speed multiplier.
   Use **Compile** to check diagnostics, then restart preview and compare with
   the original values.

A `Constant` shows its value on the node and in the Inspector. Several nodes
share the same name, so use the connections and types above to identify them.

<span id="gpu-fluid-velocity"></span>

### Fluid2D velocity: carry particles with the solver

1. Open `Assets/Samples/GpuFluidVelocity.lfxproj` and save a separate copy.
   `Particles following fluid` is in the Effect Graph and the `Fluid 2D smoke`
   node is in the root's [Local Field graph](local-field.md#open-the-local-field-graph),
   so both are in the same scope. No graph wire is needed: the particles read the
   fluid's fields by name.
2. Open `Particles following fluid`. The **Local Field** card at the top of its
   Flow shows `velocity` and `density`, which read the `Fluid 2D smoke` node's
   Velocity and Density fields and read zero outside the fluid area. The fluid
   solver runs before the particles in the same frame.
3. Open **Update → Edit Graph** and inspect the **Kernel Graph**.
   `Position` on **Particle Stage Input** connects to `Sample Field · velocity`,
   which reads the fluid velocity at the particle's position. Its output is
   written to `Velocity` and also multiplied by `DeltaTime` from **Emitter State
   Input** to advance Position. `Sample Field · density` raises the particle's opacity
   where the smoke is dense. Spawn places particles near the smoke source,
   with capacity `2048`, `100` per second and a `4`-second lifetime.
4. Connect a compatible engine, set preview to `60` FPS and `0–600`, and play.
   You should see yellow particles carried by the smoke and glowing brighter in
   dense smoke. The fluid's output plane is off so the particles are easier to
   see; turn **Output plane** on in the fluid workspace to compare.

To make the particles follow the flow more slowly, change the Update graph.
Drag from an output pin to an input pin, or from an input pin to an output pin, to connect nodes.

1. Press `Space` or right-click inside the kernel canvas to add a `Mul` node (`Vector3`). Select the `Constant : Vector3` connected to the new Mul's B and edit its `X / Y / Z` components in the **Inspector** panel (`0.5, 0.5, 0.5`).
2. Connect the output of `Sample Field · velocity` to input A of the new `Mul : Vector3`. This replaces the existing connection to A.
3. Connect the new Mul's output to input A of the existing `Mul : Vector3` that multiplies by time (its B is wired from `DeltaTime` on **Emitter State Input**).
4. Wire the new Mul's output directly to `Velocity` on **Stage Output**. The same multiplier now applies to both the velocity output and the calculation that advances Position.
5. Use **Compile** to check diagnostics, restart preview and compare. The yellow particles should follow the fluid more slowly than before.

Outside the fluid area these fields read zero. See
[Local Field](local-field.md#read-a-field-from-gpu-particles) and
[Fluid: Drive another GPU particle system](fluid.md#drive-another-gpu-particle-system).

<a id="bounce-off-planes-spheres-and-boxes"></a>
### Bounce off planes, spheres and boxes

**Collide Shape** in Spawn or Update bounces particles off a plane, a sphere or a box without a Field or the scene depth. Pick **Shape** (Plane, Sphere, Box, Inside a sphere, Inside a box) and the **Output** (position, velocity or hit) in the Inspector; use one node per output with the same inputs: the moved **position**, the **velocity**, **settings** (radius, bounce, friction), **center** (the plane point or the shape's centre) and **size** (the plane normal, (sphere radius, 0, 0) or the box half size). In a kernel's text: `collideShape("box inside:velocity", next, @Velocity, float3(0.05, 0.5, 0.1), center, halfSize)`. It gives the same results as the CPU [Collide Plane / Sphere / Box](cpu-particles.md#collide-with-planes-spheres-and-boxes) nodes and compiles to ordinary GPU math, so every engine runs it. Try `GpuCollideDebris`.

Turn on **Radius from Size** in the Inspector to take the radius from the particle's Size, times a **Size Factor**, instead of the first number of settings; bounce and friction stay there. The rule is [the one of the CPU nodes](cpu-particles.md#radius-from-the-size). Give all outputs of one collision the same factor. In a kernel's text add `:size` or `:size 1.5` after the output: `collideShape("plane:position:size 1.5", …)`. **Collide** on a Scene Depth or SDF Field has the same option.

### Events: deaths and Emit Event {#gpu-events}

A GPU system can be the source of [Event Points](point-sets.md#gpu-event-points). Its deaths are recorded by themselves; add **Emit Event** in Spawn or Update to record a particle at other moments: when its input is above 0.5, the particle becomes an event as it was at the start of the step. In a kernel's text: `let fired = emitEvent(saturate((@Age - 0.1) * 1000));`. GPU readers see the events one frame later; CPU readers get them 2–3 frames later.

**Spawn from hits.** Collide Shape's **hit** output is 1 on a step that touches the shape. Wire it into Emit Event to make the hits events, and multiply the Lifetime by 1 − hit to end the particle there: `let fired = emitEvent(hit); @Lifetime = @Lifetime * (1 - hit);`. The event is the particle at the start of its landing step, so it is up to one step's movement above the surface. `GpuCollideSplash` does this for rain drops; its CPU Splash reads the hits.

**Spawn from GPU events on the GPU.** Another GPU system can spawn K particles per event without the CPU: in its Emission, add **Point Set Count** (Count **Events so far**) of the Event Points set × K into the Requested total, and in Spawn start each child at its event with Point Set Sample, Index = Floor(**Spawn Index** ÷ K). The GPU counts the events, decides the spawn range and spawns the children one frame after the events. K is 1 to 1024; a step spawns at most the capacity and drops the rest; GPU Constraints cannot be used with it. `GpuFireworks` does this ([Event Points](point-sets.md#gpu-event-points)).

### Bounce off the scene

Add **Scene Depth** to the effect's World Field graph, then use **Collide** in Update: it takes the
next position, the velocity and (radius, bounce, friction), and gives back the position and velocity after a hit.
Only what is on screen collides. See
[Fields: Collide with the scene](fields.md#collide-with-the-scene-scene-depth).

### Spawn on a procedural mesh (Point Sets)

Make a Point Set in the effect's **Attribute Graph** (a procedural model wired to **Point Set Output**,
see [CPU Particles](cpu-particles.md#emit-from-a-procedural-mesh-point-sets)). In a Spawn kernel:

1. **Point Set Sample** picks a place on the set. Choose the set and **surface** (area-weighted on the
   triangles) or **vertex**. Leave the index at -1 for a random pick. Set **Stream** to a different number
   when one kernel needs two unrelated picks.
2. **Read Point Attributes** reads Position, Normal, Tangent, UV0, UV1 or Color at that place.
3. **Point Set Info** gives the point or triangle count.

A Point Set name that is not in the Attribute Graph stops the compile with a message that names it.

### Constraints {#gpu-constraints}

The **Constraints** card in a GPU particle's Flow (after Update) keeps the distance between particles
that a ◆ topology of this particle links, as the CPU [Constraint Solver](constraints.md) does. It runs after
Update and before rendering, so renderers and topology see the constrained positions.

1. Build the links in the particle's **Topology Graph**: for a rope, Source → **Chain** → Topology Output
   (set **Break longer than** so separate strands do not join); for cloth, **Custom Topology** rules that
   link each particle to its neighbour in the row and the row below. Spatial, Shortest Path and Neighbor
   Propagation work too; Trail and Radial join no pairs. A Merge links every branch.
2. Click **Add Constraints**. This also declares the `InvMass` attribute.
3. Type the topology's name under **Stretch links**, and optionally another one under **Bend links**
   (links with **Bend compliance**, so strands and cloth resist folding). A pair in both is a Stretch link.
4. Pin particles by writing `InvMass` in Spawn: 0 holds a particle still, 1 (the default) lets it
   move. A negative or non-finite value also pins it. Scale forces by `@InvMass` so they do not push pinned particles (for example, compute `min(mod(Particle ID, 8), 1)` with math nodes to pin the first particle of every 8).

5. Tune the solver:
   * **Iterations** (1–32) and **Substeps** (1–8): higher values bring the links closer to the stiffness
     Compliance asks for and cost more.
   * **Compliance:** 0 is rigid. Larger values let links stretch.
   * **Damping** (0–1): removes this fraction of the velocity each step.
   * **Break stretch:** 0 never breaks. Above 1, a link breaks for good once it is longer than its
     rest length × the value.
   * **Add shape:** a [Constraint Shape](constraints.md#constraint-shapes) (Plane, Sphere or Box, at most 8) holds
     linked particles outside or inside it. **Collide radius** and **Collide friction** count for all shapes.

The topology built at the end of a step links the next step. A link keeps its rest length while the
topology gives it; it takes it in the first step both of its particles are alive, from their positions
after that step's Update; it is forgotten when the topology drops it, and a broken link stays broken while
both ends live. Two optional Float attributes: `RestScale` (default 1) scales a link's rest length (the mean of
its ends; a negative value counts as 0) and `Tension` receives the largest stretch of the particle's links after each step. Only
particles with a live link are corrected and damped; the others keep their Update position and velocity.
A particle has at most 8 links (the lowest partner ids are kept), and a system has at most 8 Ribbon
renderers, Topology Points and link topologies (one a merged branch) together. The card shows the cost
as particles × 8 links × iterations × substeps.

## Open the particle program

1. In **Node List → Core / GPU**, add **GPU Particle** to the main graph.
2. Double-click **GPU Particle** to open its Flow.
3. Use **Edit Graph** on a Spawn or Update card to edit its calculations.
   **Flow** returns to the flow; **Main graph** returns to the main graph.

The cards show the order the stages run in, not a live trace.

| Stage | What to edit |
| --- | --- |
| **Spawn** | Initial values, such as Position, Velocity, Lifetime, Size and Color. Size is the full width and height in metres, the same as on CPU particles: a sprite of Size (1, 1) is 1 × 1 m on both. |
| **Update** | Motion while particles are alive. Read the current values, calculate the next ones and write them back. Multiply a rate per second by `deltaTime`. |
| **Renderers** | How the particles look: a Sprite, a Model, a Metaball surface or a Ribbon along a ◆ topology, each drawn with the material on its own Material pin. Each Sprite and Model has a Render Graph that places it for the camera; it changes only the drawing, not the particle values. |

### Choose the initial Spawn shape

The **Spawn position shape** of the Spawn card sets where new particles start:
**Point**, or a shape of the Attribute Graph. **New: Sphere**, **New: Box** and
**New: Circle** make one in one step. Then set its size and the **Pick**: Inside,
Surface, Edge or Points. A pick that does not fit the shape is grey and says why;
see [Emit from Shape](point-sets.md#emit-from-shape). The shape adds a random
offset to the Position written in Spawn, or to the emitter position if Spawn
writes none.

Set **Particle capacity** at program level and apply the change with the
checkmark. Capacity limits the particle storage; it is not an emission rate.

## GPU renderers and materials {#gpu-renderers-and-materials}

Each renderer card in a GPU Particle has its own **Material** pin on the GPU Particle (shown as *card name: Material*), and a GPU Model Renderer also a **Model** pin. Wire an **Engine Material** or a **Procedural Material** to a Material pin, and an **Engine Model** or a **Procedural Model** to a Model pin. Renderers have no texture pins or texture settings: put a texture in the material (an **Engine Texture** on an Engine Material's texture pin, or a **Procedural Texture** inside a Procedural Material).

| Card | Nothing on Material | Engine Material | Procedural Material |
|---|---|---|---|
| **GPU Sprite Renderer** | A plain square in the particle's colour, blended as alpha | Draws each quad with it; it can read the flipbook and Render Graph colour ([Engine materials](engine-integration.md#engine-materials)) | Draws each quad with it |
| **GPU Model Renderer** | The model's own materials (Engine Model), or white (Procedural Model) | Replaces an **Engine Model**'s own materials, or draws a **Procedural Model** (one material, on slot 0) | Colours a **Procedural Model** |
| **GPU Metaball Renderer** | The built-in lit vertex-colour surface | Draws the surface with it (in Godot through `libera_metaball.gdshaderinc`) | Draws the surface with it |
| **GPU Decal Renderer** | The whole decal box in the particle's colour | Projects it (a material made for the engine's decals) | Not allowed |
| **GPU Ribbon Renderer** | The built-in white strip, times point colour and Tint | Turns the strips into a camera-facing surface each frame and draws it with the material (exactly one material) | Puts its texture on the strip and decides the blending |

On a GPU Model Renderer an Engine Material goes on both kinds of model, and a Procedural Material only on a Procedural Model: on an Engine Model it stops the build with a message. See [Ribbon renderer](ribbon-renderer.md#ribbons-of-gpu-particles) for the GPU ribbon details.

Alpha-blended GPU sprites and models can be drawn back to front with **Sort particles** on the card, as on CPU
renderers ([Draw smoke back to front](cpu-particles.md#sort-particles)).

With a Procedural Material on a card, the card's Inspector shows **Particle values → Material**: pick which particle attribute feeds each **ParticleParam** of the material. **Automatic** takes your attribute with the same name and number of values; if the GPU Particle has none, the effect does not compile until you choose one. Metaball cards have no such links (their surface fuses many particles); drive the surface through the Render Graph's Color.

## Use Sprite editor animation and layered parts

Open **Window → Sprite Animation** and author the cells, frame order, durations or
layered parts. Select the GPU Particle and choose **Apply to selected node**: the
animation goes on its GPU Sprite Renderer and the texture into the material wired to
the GPU Sprite Renderer's Material pin — the first texture of an Engine Material, or a new
built-in Sprite material when nothing is wired. A Procedural Material keeps its own
textures; set them inside the material.
**Load selected node settings** reopens the authored data. No animation kernel needs
to be built by hand.

Each particle plays the animation from its own age. Layered parts keep their
keys and order inside each particle without adding more particles, though more
parts mean more drawing work. The editor's range, loop and FPS control playback.
The material plays the animation: the built-in Sprite material does so by itself,
your own material when it uses **Sprite Flipbook** in a Procedural Material (or reads the flipbook values in an engine shader; see [Engine materials](engine-integration.md#engine-materials)). Turn on **Frame blending** on the GPU Sprite
Renderer to crossfade frames in slow motion.

## Edit a kernel

[![Update kernel graph of the GpuCurlTurbulence sample](images/editor/gpu-kernel-en.png)](images/editor/gpu-kernel-en.png)

1. Open a Spawn kernel and select the `Constant` driving **Stage Output** → **Lifetime**.
   For a first experiment, change its value in the **Inspector** panel, then compile. This
   changes particle lifetime, not the lifetime of the enclosing CPU effect. When the effect [finishes](signals-and-lifecycle.md#finish), it waits for GPU particles at its root as long as this Lifetime allows.
2. To add a calculation, press `Space` (or right-click) on the canvas, search for the operation,
   and connect its output to a compatible input. Select a node to inspect and edit its
   settings (including `X / Y / Z / W` vector components, result type, and custom attributes) in the main **Inspector** panel.
3. Drag from **Particle Stage Input** pins (`Position`, `Velocity`, `Age`, custom attributes, **Particle ID**) and **Emitter State Input** pins (`DeltaTime`, `Time`, `Emitter Matrix`, `Delta Matrix`, `Emitter Position`) into math nodes, and wire results into **Stage Output** pins (`Position`, `Velocity`, `Color`, `Size`, `Rotation`, `Age`, `Lifetime`, or custom attributes).
   When no node is selected, the **Inspector** shows the stage settings: in Update, **Customize Age Update** (Age otherwise advances by itself); the **Custom Attributes** list, where **+ Add Custom Attribute** adds a named, typed attribute (one that no kernel writes takes no memory and reads 0; the list says so); and **Alive**. How many particles are born is set in the [Emission](cpu-particles.md#emission-host-graph) graph, not here.
   Check **Diagnostics** for mismatched types, missing inputs, or invalid flow.

Drag from an output pin to an input pin (or from an input to an output) to connect nodes. Connecting a new
wire to an input replaces its previous connection. Adding a node alone does not
change the particles: check that its result reaches another calculation or the
**Stage Output**.

To send particles to a target or spring them home, declare `Target`, `TargetColor` and `Home` custom attributes and use the **Spring**, **Arrive** and **Arrive Progress** operations; see [Goals](particle-goals.md#gpu-particles).

### Standard modules in kernels {#gpu-standard-modules}

The [CPU standard modules](cpu-particles.md#standard-modules) have GPU counterparts: short kernel texts with the same math and the same setting names. Paste one into the text form of a Spawn or Update kernel. The MCP tool `gpu_modules` lists them and joins several into one text with your settings. The `GpuStandardModules` sample runs one stack on a CPU row and on a GPU row side by side.

| Stage | GPU module |
| --- | --- |
| Spawn | **Initialize Particle** (no Mass), **Sphere Location** (Inner Radius Ratio 0 = inside, 1 = surface), **Box Location**, **Torus Location** (Minor Radius 0 = a circle), **Add Velocity**, **Add Velocity from Point**, **Inherit Velocity** |
| Update | **Size / Color / Alpha / Velocity / Rotation over Life**, **Rotation Rate**, **Size by Speed**, **Color by Speed**, **Limit Velocity**, **Point Attraction Force**, **Kill in Sphere**, **Kill in Box** |

For example, Initialize Particle with the defaults:

```
@Lifetime = lerp(1, 2, random(@Seed, 1000u));
let initializeParticle_variation = lerp(1 - 0, 1 + 0, random(@Seed, 1001u));
@Size = float2(0.2, 0.2) * initializeParticle_variation;
@Color = float4(1, 1, 1, 1);
@Rotation = lerp(0, 0, random(@Seed, 1002u)) * 0.017453292519943295;
```

* The modules give the same result as the CPU module, random ones included: a GPU particle draws the same random numbers as the CPU particle born in the same order with the same Seed (see [Random numbers](#random)). The three engines check this on the sample.
* The **Location** texts add their place to Position, so put them after the line that sets it. To emit from any shape of the Attribute Graph, choose it at the [Spawn step](#choose-the-initial-spawn-shape) instead.
* **If you replace an old Emitter Box, Emitter Sphere or Emitter Circle node:** Box Location takes the full size, the old node took half of it, so double your numbers. Torus Location lies on the ground (XZ), the old circle stood upright (XY). To stand it up, swap the second and the third value in the last line of its text. A circle with a radius of 1 that stands upright:

  ```
  let ring = random(@Seed, 0u) * 6.283185307179586;
  @Position += float3(cos(ring), sin(ring), 0);
  ```

* The texts leave out the CPU modules' curves (**Scale Curve**, **Alpha Curve**): add an FCurve in the kernel graph.
* **Spawn per Unit Distance** and **Camera Offset** need no GPU text: use the CPU modules in the GPU Particle's Emission graph and in its renderer's Render Graph.

### Your own GPU nodes {#own-gpu-nodes}

A project can have its own GPU nodes, made from the built-in ones with a short formula. Put a file named `liberafx-node-pack.json` in a sub-folder of the project's node folder:

```json
{
  "schemaVersion": 1,
  "id": "studio.nodes.fx",
  "version": "1.0.0",
  "operators": [
    { "id": "Pulse", "displayName": "Pulse", "typePolicy": "FloatUnary",
      "inputs": [{ "id": "time", "type": "Float" }],
      "graph": "0.5 + 0.5 * sin(time)" }
  ]
}
```

The first part of the pack's id is the project's owner name, here `studio`. Set it once under **Settings > Project > Node Packs**.

The node is now in the kernel's node search. **Settings > Project > Node Packs** lists every pack in the folder with a checkbox. A pack is used as long as it is ticked. Untick it and its nodes are no longer offered; an effect that already uses one keeps the node, shows it marked, and does not convert until the pack is ticked again. A pack with a mistake shows the reason there. The choice is saved in the [Project settings file](editor-reference.md#servers-and-projects), so the team and the command line follow it too:

```json
"owner": "studio",
"nodePacksOff": ["studio.nodes.sky"]
```

 `time` in the formula is the node's own input, not the effect's clock: wire **Time**, **Age** or anything else to it. A formula uses its inputs, numbers, `+ - * /`, the kernel functions that only depend on their inputs, and other nodes of the same pack. A node has at most 5 inputs. If a formula has a mistake, the message shows the line and marks the place.

Changing a node of a pack changes every effect that uses it at the next conversion; the open preview follows at once. For a change in some effects only, add an input or a second node.

A kernel with such a node has no text view. On the command line, add `--nodes` and `--project` ([Batch conversion](batch-conversion.md)).

#### A node made by C# code {#own-code-nodes}

When a node needs a loop, a particle attribute or another decision that a formula cannot make, a C# DLL can build it from the built-in nodes. The DLL runs when an effect is converted, never in a game, so the node works in every engine.

1. Make a .NET 10 class library that references `LiberaFx.Nodes.Abstractions.dll`, which is beside the editor and the converter. It can use .NET and this file only.
2. Write one public class that says which code makes which node:

```csharp
using LiberaFx.Nodes;

public sealed class StudioNodes : IGpuNodePack
{
    public void Register(IGpuPackRegistry registry) => registry.Lower(new Ripple(), "Ripple");

    private sealed class Ripple : IGpuLoweringHandler
    {
        public void Lower(IGpuKernelBuilder kernel, IReadOnlyList<GpuNodeView> nodes)
        {
            foreach (var node in nodes)
            {
                var sum = kernel.Constant(0);
                for (var wave = 1; wave <= 4; wave++)
                {
                    var scaled = kernel.Add("libera.nodes.gpu/Mul", node.Inputs[0], kernel.Constant(wave));
                    sum = kernel.Add("libera.nodes.gpu/Add", sum, kernel.Add("libera.nodes.gpu/Sin", scaled));
                }
                kernel.Replace(node, sum);
            }
        }
    }
}
```

3. Copy the DLL into the pack's folder. In the pack's file, name it and write `"handler": true` instead of `"graph"`:

```json
"assembly": "StudioNodes.dll",
"operators": [
  { "id": "Ripple", "typePolicy": "FloatUnary",
    "inputs": [{ "id": "x", "type": "Float" }], "handler": true }
]
```

**A DLL is a program that runs with your permissions**, so LIBERA FX never starts one by itself. Tick **Allow … to run on this computer** under **Settings > Project > Node Packs**, and confirm the question that shows the file. Until then the nodes that need it are not offered and do not convert; the formula nodes of the same pack work.

- The permission is yours, on this computer. It is never saved in a project, so a project from somebody else cannot bring it along.
- It is for the file as it is now. After any change, also after your own build, you are asked again. Versions you allowed before keep their permission, so two projects can use two versions of a pack. Untick the box to take back the permission for the version that is shown. When the old DLL has already run, start the editor again to use the new one.
- On the command line, name the pack and the SHA-256 of its DLL: `--trust-pack studio.nodes.fx=<sha256>`. Without it no DLL runs. The message of an effect that needs one shows the exact text. A permission given in the editor does not count there.

A node made by a DLL cannot be used in a formula, and it has inputs only, no settings of its own.

#### The same node on CPU particles {#own-nodes-cpu}

A pack's node is for GPU kernels only until you say how the CPU computes it. In a CPU particle, an Effect Graph or a CPU Render Graph, a GPU-only node is an error that says what to add.

1. Give the operator a node: a [node definition file](editor-reference.md#servers-and-projects) in the node folder with `Float`, `FloatX2`, `FloatX3` or `FloatX4` ports, for example `Studio.Pulse`. Name it in the pack: `"renderNodes": ["Studio.Pulse"]`.
2. Say how the CPU computes it, with `"cpu"`:
    * `"cpu": "graph"` plays the same formula, with the same value as on the GPU. Nothing has to be built.
    * For a node made by C# code or with a shader function, write a C++ version as a [custom node](engine-integration.md), give its definition file a `"runtime"` and put its `typeId` here: `"cpu": "5d1c2a40-…"`. The game registers the C++ node, as for any custom node. The two versions are yours to keep equal.
    * Without `"cpu"` the node stays GPU only.

```json
{ "id": "Pulse", "typePolicy": "FloatUnary",
  "inputs": [{ "id": "time", "type": "Float" }],
  "graph": "0.5 + 0.5 * sin(time)",
  "renderNodes": ["Studio.Pulse"], "cpu": "graph" }
```

`"cpu": "graph"` does not take `random`, whole-number (`Int`, `UInt`) maths, or a noise seed that comes from an input; the message marks the place. The editor's own preview cannot run your C++; preview such an effect in the engine.

#### A node with a shader function (Godot and Unity) {#own-shader-nodes}

When a formula is not enough, a node can call a function that you write in shader code. This works in Godot and Unity, in Spawn and Update kernels; see [engine differences](engine-differences.md). Use a formula where you can: it works in every engine and needs none of these steps.

1. In the pack's file, write `"lsl": "StudioWobble"` instead of `"graph"`. `typePolicy` is `FloatUnary` or `FloatBroadcast`, with 1 to 4 `Float` inputs.
2. Put the function into a `.lsl` file in the pack's `shaders` folder: `float StudioWobble(float time, float speed) { ... }`. Its name starts with the project's owner name (`studio` gives `Studio`). It gets numbers and gives a number; it cannot read particles or textures.
3. Write the shaders of the project: `LiberaFxConverter shaders --project project.lfxsettings --nodes <folder> --engine godot --outdir <folder in the Godot project>`, or `--engine unity --outdir <folder>`, where the folder is named `Resources` and is under the Unity project's `Assets`.
4. Godot: set the project setting `libera_fx/shaders/project_interpreter` to the `libera-interpreter.json` it wrote. Unity finds its two files (`LiberaProjectGpuParticle.compute` and `LiberaProjectInterpreter.json`) by name. An exported game gets the files too.

**Unity needs minutes for this shader** when a function changed (3 to 5 minutes on our computer). The wait comes when the first GPU effect plays after the change. A file that did not change is not written again, so nothing compiles then. **Godot needs about 5 seconds** when the first GPU effect plays, the same as without functions of your own. Trying out a curve is quicker as a formula: a changed formula compiles no shader.

A function that does not compile is one error with the pack's file and line. Effects that use the pack's functions are then refused, and all others play. After an update of the LIBERA FX plugin, an error may ask you to do step 3 again.

The function is in the game's shaders, not in the effect. After a change, this is what you have to do:

| Changed in the pack | Existing effects | To do |
|---|---|---|
| The code of a function | play with the new code | write the shaders again (step 3) |
| Another node of the pack | play as before | write the shaders again |
| The inputs of a node (added, removed, renamed, moved) or its `typePolicy` | are refused, the message names the node | write the shaders again and export the effects that use the node |
| A node removed or renamed | are refused, the message names the node | change the effects that use it |

When an effect plays with a function that changed since its export, the engine's log has one line for the pack, with both versions. It is not a warning. The effect's statistics list its packs and mark the changed ones: `node_packs` of `get_statistics()` in Godot, `NodePacks` of `Statistics` in Unity. To make the line go away, export the effects again. Raise the pack's `version` when you change it: LIBERA FX does not compare versions, but the messages show them.

### Random numbers {#random}

GPU and CPU particles draw the same random numbers. A particle's **Seed** comes from the system's **Seed** and the order the particle was born in, so the fifth particle of a GPU Particle with Seed 1 has the same Seed as the fifth particle of a CPU Particle with Seed 1. `random(@Seed, n)` then gives the value a CPU **Random Float** node with that Seed and **Sample Index** n gives. Moving an effect from CPU to GPU keeps its random look.

* Set the system Seed with the MCP edit `seed` (0 to 16777215, default 1, as a CPU Particle).
* Each instance of the effect mixes its own **instance seed** into the system Seed, on the CPU and the GPU alike (and into the Seed of Random nodes in its Effect Graph and Emission), so instances vary. The same instance seed gives the same result, and CPU and GPU particles draw the same numbers for it. A placed effect's instance seed is the game's: **Seed** on the Unity Spawnable component and the Unreal Spawnable component (Blueprint **Set Seed**), `seed` on the Godot `LiberaFxEffect` (default 0). Set it before play. A spawned instance gets a stable seed of its own.
* **Fixed Seed** (Effect inspector, MCP `libera_fixed_seed`): every instance uses this seed, for demos and comparisons. Off by default.
* A CPU Random node's **Node Seed** (0 to 65535) picks the node's own sequence: two nodes that differ only in Node Seed draw different values. On the GPU, the same draw is `random(seed, sampleIndex, nodeSeed * 65536u)`.
* `random(seed)`, `random(seed, sampleIndex)` and `random(seed, sampleIndex, stream)` take whole numbers (`uint`); a left-out input is 0. The value is between 0 and 1, never 1.
* Emitter shapes, Point Set sampling and the particle's random value in a renderer (Render Particle **Seed**, Particle Points UV0.y) follow the same rule.
* Values after the random number can differ by float rounding (the GPU computes in 32-bit floats, the CPU partly in 64-bit).

### Matrices

**Emitter State Input** gives **Emitter Matrix** and **Delta Matrix** as Matrix pins, with the same names and values as the CPU Emitter Input: Delta Matrix is the change of the Emitter Matrix since the previous step (the identity on the first step), and **Emitter Delta Position** its move. The Owner Discontinuity **Delta Matrix** is among the Discontinuity pins. A Matrix pin connects only to these operations:

* **Decompose Transform**: pick the output in the Inspector: **Position**, **Rotation (degrees)** (X roll, Y pitch, Z yaw), **Scale** (a mirror shows as a negative X), **Valid** or **Rotation (Quaternion XYZW)**. It gives the same values as the CPU node. A matrix that is not move, rotate and scale (a shear or a perspective) gives zeros, the identity quaternion and Valid 0.
* **Transform Point** (moves a point by the whole matrix) and **Transform Direction** (rotation and scale only).

An unconnected Matrix input is the identity. In the text form, write `decompose("quaternion", emitterMatrix)`, `transformPoint(emitterDeltaMatrix, @Position)` and `matrix(16 numbers, row by row)`. The same Decompose Transform also works in a GPU renderer's [Render Graph](render-graph.md).

To use less on weaker hardware, add **Scalability** (one value per quality tier) or read the **Quality Tier** uniform; both follow the game's quality setting live. See [Quality and Platform Limits](scalability.md#in-gpu-particles).

## Compile, export, and verify in the engine

Run **Compile** and fix any diagnostics, then export the effect as a `.lfxp`
package, the same as a CPU effect. A successful compile does not run the GPU:
play the package in the engine to check the motion and look. Use an engine SDK
from the same release. See [Connect and deliver](production-workflow.md).

Follow [Sprite Animation](sprite-animation.md) for the steps to cut cells, arrange frames and apply them.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
