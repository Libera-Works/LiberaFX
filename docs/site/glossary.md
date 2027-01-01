---
title: Glossary
---

# Glossary

Start here when a guide uses an unfamiliar word. Names in **bold** may also
appear in the editor or Node List.

[Graphs](#graphs) · [Time and lifetime](#time) · [Groups](#groups) ·
[Engine and files](#engine) · [Assets and drawing](#assets) ·
[Fields and topologies](#world) · [GPU particles](#gpu) · [CPU particles](#cpu) · [Editor tools](#editor)

<span id="graphs"></span>

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Graphs

| Term | What it means |
| --- | --- |
| VFX | Visual effects, such as a spark, dust puff, or an afterimage. |
| Graph / node | A graph is the effect's diagram. A node is one box that does a job, such as waiting, adding values, or asking the engine to draw something. |
| Carina | The language of every effect, and the form that the file keeps. The graph and the text are two views of it: one line is one node. See [LIBERA FX Carina](carina.md). |
| Code node | A Graph Group that is written as lines of text, for a calculation. See [Write a calculation as text](code-node.md). |
| Pyxis | The instructions that the converter makes of the graphs of an effect, before it writes the package. They are made anew each time and never saved in the project. Nobody writes them; [`inspect --pyxis`](batch-conversion.md#inspect) shows them. |
| Vela | The language of the runtime shaders (`.lsl` files): each is written once, and the converter makes the shader of each engine from it. An effect needs none. See [LIBERA FX Vela](shader-language.md). |
| Pin / exposed port / connection | A pin is a connection point on a node. A line connects an output pin to an input pin. An **exposed port** is a pin that can be connected from outside its Group. |
| Parameter / default | A parameter is a value used by a node. A default is the value supplied initially; for example, a Delay can start with `0.55` seconds. |
| Type | The kind of value a pin accepts: **Scalar** is a number that can have a fraction, **Int** is a whole number, **Bool** is true or false, and **Vector3** is three numbers, often X, Y, Z. **Color** includes color channels and alpha (opacity). |
| Matrix / transform | A transform describes placement, orientation, or scale. A Matrix can represent such a transform so that several operations can be applied together. |
| Matrix types | A Matrix pin has one of three types. **3x3** holds rotation and scale. **3x4** adds translation; Owner Matrix, Transform, Extract TR Matrix, Render Context and Spawn/Group matrix pins use it. **4x4** is a full matrix; Render View and Matrix Input Properties use it; a Matrix Output Property takes any type and hands the host four rows. Matrix nodes (Multiply, Inverse, Transform Point, Decompose, Break) follow the type wired into them. Compose Matrix picks its type with **Matrix type** (3x4 by default). An unconnected Matrix input is the identity. Mixing types in one node is a compile error that names the conversion node to add: **To Matrix 4x4**, **To Matrix 3x4** or **To Matrix 3x3**. |
| Quaternion | Four numbers describing a rotation, not four Euler angles. Normalizing keeps it suitable for rotation; multiplication combines rotations, and Slerp blends between them. See [quaternion conventions](quaternion-random.md). |
| Seed / sample index | The seed selects a repeatable random sequence; the index selects a sample from it. Neither depends on evaluation order, so a particle keeps its own result. In particle stages an unconnected seed is the particle's own, and an unconnected index of 0 is made from the node's id. See [random nodes](quaternion-random.md). |
| Signal / Sequence | A **Signal** says “do this now”; it does not carry a numeric value. A Signal output connects to one destination. Use **Sequence** to run several branches in order, one connection per output. |

For a worked example, see [Graph authoring](authoring.md).

<span id="time"></span>

## Time and lifetime

| Term | What it means |
| --- | --- |
| Frame / FPS / playhead | A frame is a numbered step on the timeline; FPS is frames per second. At 60 FPS, 120 frames represent two seconds. The playhead marks the current preview position. |
| Timeline key / F-Curve key | A timed Signal key triggers an event. An **F-Curve** key defines a value at a point on a curve, such as opacity `0.5` at one second. Interpolation determines the values between keys. |
| Effect Age / local time / delta time | Effect Age is time since the whole effect started. Local time inside a spawned instance starts when that instance starts. Delta time is the amount of time elapsed in one update. |
| Life Time / Destroy | **Life Time** sets a deadline; it is not the preview loop length or an F-Curve. Children and scheduled work may still need to finish after the deadline. The **Destroy** Signal marks the end of an instance's lifetime when that event is exposed by the graph. |

<span id="groups"></span>

## Groups

| Term | What it means |
| --- | --- |
| Root / child graph | The root graph is the top-level diagram. A child graph is a diagram inside a group. |
| Graph Group | A reusable collection of nodes with selected pins exposed to the outside. It does not create independent running objects. |
| Spawnable Group / instance | A Spawnable Group creates a running copy called an instance, with its own local time and lifetime. Several instances can run at once; a burst can start while another burst is still playing. |
| Group asset / revision / lock | A Group asset stores a reusable definition. A revision is a saved version of that definition. Locking protects the shared structure without locking the exposed values you set on individual instances. |

<span id="engine"></span>

## Engines and files

| Term | What it means |
| --- | --- |
| Engine / host / runtime | Unity, Unreal Engine, or Godot can act as the host that loads the effect and supplies game data. The LIBERA FX runtime evaluates the compiled effect; the engine draws it. |
| SDK / integration | The SDK is the set of files needed to use LIBERA FX in an engine project. The integration connects that engine to the runtime. |
| Compile / Converter / bytecode | Compiling translates the editable graph into instructions for the runtime. The Converter can do this without opening the editor. Those instructions are called bytecode. Successful compilation does not mean the effect has played or drawn a frame. |
| `.lfxproj` / `.lfxp` | `.lfxproj` is the editable project. `.lfxp` is the compiled package used for production playback and Live Preview, including simple graphs, child effects and timed Signals. Keep the `.lfxproj` for future edits and use a matching editor, converter and SDK release. |
| Target engines | The engines an effect is made for, chosen in the root effect settings. Each engine asset slot holds one asset per target engine, and **Export VFX...** writes one package per engine (`Name.unreal.lfxp`, `Name.unity.lfxp`, `Name.godot.lfxp`). See [Engine resources per engine](production-workflow.md#engine-resources). |
| Game I/O / script action | Game I/O is the named exchange of values and events between a game and an effect. A supported `action.*` output can call a game script; it is not a script node inside the editor. |

See [Engine integration](engine-integration.md) for a first playback example.

<span id="assets"></span>

## Assets and drawing

| Term | What it means |
| --- | --- |
| Asset / binding | An asset is a file or object such as a texture or model. A binding tells the integration which asset to use. Two files with the same name are not necessarily the same asset. |
| Texture / mesh / material | A texture supplies image data, a mesh describes a shape, and a material controls how a surface looks when drawn. |
| Sprite / atlas / cell | A sprite is a flat image used for drawing. An atlas packs several images into one texture; a cell is the rectangular part of that texture used for a frame or part. |
| Rendering / preview | Rendering produces visible pixels. Preview lets you inspect the effect before shipping. A connected preview client or a successful transfer does not prove that the engine drew the effect. |
| Draw call / batching / instancing | A draw call asks the GPU to draw something. Batching groups compatible work; instancing draws copies of the same mesh using different transforms or other supported per-copy values. Different materials or transparent ordering can prevent grouping. |
| Ribbon / point history | A ribbon is a strip joining a sequence of points. A point history records recent positions, so moving one input can leave a trail. A [Ribbon renderer](ribbon-renderer.md) turns these points into visible triangles. |
| Target / render target slot | Every renderer draws into a Target: the Framebuffer (the visible screen) or a Render Texture, a named screen buffer of the project (a slot such as Distortion) that a post-process reads. See [Render Target](render-targets.md). |
| Draw Order / Draw Stack | The order in which an effect's renderer cards draw. The Draw Order card on the document's cards opens the Draw Stack, one list per scope (the effect and each Spawnable Group) where you drag renderers; higher in the list draws first (behind). See [Draw order](draw-order.md). |
| Sort Group / Global Order | A Sort Group is a set of renderers of one scope that sorts as a whole against other effects; its Global Order (−128 to 127) decides how: higher draws in front, whatever the distance. Inside a group the Draw Stack order applies. See [Draw order](draw-order.md). |
| Bounds | The box a renderer's draw stays inside, which engines use to cull and sort it. Each renderer card is **Auto** (the engine measures the drawn instances and adds the padding) or **Fixed** (an authored centre and half size, in metres in the scope owner's space); GPU renderers are always Fixed. See [Draw order](draw-order.md#bounds). |

<span id="world"></span>

## Fields and topologies

| Term | What it means |
| --- | --- |
| Effect Graph / World Field / World Topology | The graphs of every file. A file opens on cards: **World Field** collects and publishes World Fields, **World Topology** builds points and lines from them, and the **Effect Graph** is where you edit the effect's nodes and decide how it looks. Click **Edit Graph** on a card to open it, and the file name in the breadcrumb to come back. A particle's own **Topology Graph** opens from its Flow. |
| Local Field / World Field | A field is spatial data with a meaning and unit, such as velocity or density. A **Local Field** is read only inside the same effect, such as a fluid or a Flow Map Field; a scope reads its own and its ancestors' Local Fields (see [Local Field](local-field.md)). A **World Field** is shared with every effect in the world by tags: make it with Collect Libera Particles, Primitive Field or Collect External Shapes (shapes from the game) and read it with a World Field node. |
| Local Topology / World Topology | A topology is a rule for points and how they connect. A **Local Topology** is built from this effect's own particles or points and is edited in each particle's **Topology Graph**; a **World Topology** from points a World Field collected from the world. Either can be drawn with a Ribbon renderer. |
| Tag | A name on an effect or node, with dots joining parent and child, such as `Ki.Blue`. A World Field collects only what its tags match. |
| Actor Field | A game character (or any object) that effects react to: a **Libera Field Source** on it registers tagged shapes, one per listed bone, with a strength and four Channels, and **Collect External Shapes** pushes particles Out or Around them. See [Actor Field](fields.md#actor-field-characters-that-push-effects). |
| Scope / provider / publisher | A scope is the part of an effect whose outputs can be handed over directly: the root or a Spawnable Group. A child scope also sees its ancestors' Local Fields, never a sibling's or a child's. A **provider** gives a Local Field or other output to its scope (such as Fluid 2D); a **publisher** puts a World Field into the world with tags. |

<span id="gpu"></span>

## GPU particles

| Term | What it means |
| --- | --- |
| CPU / GPU | The CPU handles general game and graph execution. The GPU can do many similar calculations in parallel, such as updating the positions of thousands of particles. |
| Flow / pass | A Flow shows the card's stages (**Emission → Spawn → Update → Connect → Renderers**). On the GPU, a pass is one compiled processing step, such as updating particle positions or drawing them. |
| Attribute | A value stored per particle, such as Velocity or a custom attribute you add on the **Particle** card. |
| Resource / buffer / render target | A resource is data used by the GPU. A buffer stores values such as particle positions. A render target receives drawing output; a RenderTexture keeps that output in a texture instead of displaying it directly. Not every resource is a render target. |
| Ping-pong buffers / synchronization | Ping-pong uses two storage areas: read the old state from one and write the new state to the other, then swap their roles. Synchronization ensures later GPU work can safely use earlier results. |
| Fluid field / dye / projection | A fluid field stores a grid of values such as velocity or dye density, rather than individual particles. Dye is transported color, not a liquid surface. Projection approximately reduces velocity divergence by solving a pressure field. |
| Free surface / shallow water | Free surface tracks water and air in a side-view grid. Shallow water tracks one depth and horizontal momentum per cell on a flat bed. Their state and surface renderers differ. |
| Provided output | A provider exposes display color or raw fields directly to drawing and particle consumers in the same scope. |
| Cell force / field mask / CFL | Cell forces evaluate noise and math on each grid cell. A field mask weights the force using density, depth or temperature. A CFL bound limits a water step according to cell size and propagation speed. |
| Spawn / Update / Renderers | **Spawn** sets initial particle values; **Update** changes them over time; **Renderers** draw the particles using their Render Graphs. GPU Spawn initializes particles; a Spawnable Group creates child graph instances. |
| Shader | Code intended to run on the GPU; exported source alone is not a playable effect. |

See [Particles on the GPU](gpu-particles.md).

<span id="cpu"></span>

## CPU particles

| Term | What it means |
| --- | --- |
| Emitter / rate / burst | An emitter creates particles. A rate spreads creation over time; a burst creates a requested group at an event. A shape determines where they begin. |
| Spawn / Update graph | Spawn sets a new particle's starting values. Update changes each live particle over time. |
| Pool / capacity / batch | A pool reserves storage for a maximum number of live particles. A batch groups particle drawing work; creating many individual Draw nodes is not the same as a particle system. |
| Target / Home / Spring / Arrive | A particle's stored goal (Target, Target Color) and birth position (Home). Spring pulls toward a goal like a damped spring; Arrive lands on it at a set time. See [Goals](particle-goals.md). |
| Connect | The stage of a **Particle** card between Update and the renderers. Its Topology and Constraint cards run from top to bottom: a Topology joins particles, a Constraint corrects them, and a line is drawn on the corrected particles. See [Constraint Solver](constraints.md#connect). |
| Constraint Solver / InvMass | The card at the bottom of a Constraint's graph. It keeps the distances of particles that a ◆ above it links (Stretch and optional Bend links): ropes, chains, cloth. InvMass (inverse mass, default 1) scales how much a particle moves; 0 pins it. See [Constraints](constraints.md). |

See [Particles](cpu-particles.md) for the current supported nodes,
interaction rules and limits.

<span id="editor"></span>

## Editor tools

| Term | What it means |
| --- | --- |
| Dock / inspector / outliner | A dock is a panel that can be placed alongside other panels. The inspector shows editable properties; the outliner lists nodes already in the graph. |
| Diagnostic / log / profiler | A diagnostic identifies a problem such as an incompatible pin. The log records messages over time. A profiler reports work and timings from a supported running preview. |
| MCP | Model Context Protocol is how compatible clients call editor tools. Connecting to those tools is separate from permission to send project data to a model. Keep access credentials private. |

See the [Editor reference](editor-reference.md) for where to find each tool.
