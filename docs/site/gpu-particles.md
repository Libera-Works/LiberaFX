---
title: Particles on the GPU
---

[Home](index.md) · [Particles](cpu-particles.md) · [Editor reference](editor-reference.md) · [Built-in nodes](node-reference.md)

# Particles on the GPU

> **Audience:** Effect Artists & Designers — simulate large particle counts on the GPU with the same **Particle** card and the same graphs you use on the CPU.

LIBERA FX has one **Particle** card. Its first Inspector setting, **Runs on**, selects **CPU** (the default) or **GPU**. On the GPU you edit the same Flow (**Emission → Spawn → Update → Connect → Renderers**), the same **Particle Stage Input** / **Particle Stage Output** and **Emitter Input** nodes, the same **Standard modules**, **Graph Groups**, **Variables**, and **Custom attributes** as on the CPU. See [Particles](cpu-particles.md) for everything that works the same on both.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## When to choose the GPU, and how to switch

Choose **GPU** when an effect fills space with many particles — sandstorms, snow, mist, sparks from a fluid, or thousands of embers — and does not need per-particle CPU Signals, neighbour searches (**Nearby Particles** / **Read Particle By ID**), or values sent back out to the Effect Graph.

To create or switch a **Particle** card:

- **Create directly on GPU:** the Effect Graph's add menu has **New CPU Particle** and **New GPU Particle**. Both place the same **Particle** card; **New GPU Particle** starts with **Runs on** set to **GPU**.
- **Switch an existing card:** select the **Particle** card and change **Runs on** between **CPU** and **GPU** in the Inspector. What does not run on the GPU turns grey and says why. Switching changes only that one setting: every graph, wire, custom attribute, variable, and renderer stays in place. Switching back restores the exact card, and switching is one undo step.

No custom shader is required. For grid-based smoke, fire, or water, use a [Fluid](fluid.md). See [GPU terms](glossary.md#gpu) for definitions.

## What does not run on the GPU

Inside a **Particle** card with **Runs on** set to **GPU**:

- The node list, `Space` search, right-click menu, and wire drop offer only nodes that run on the GPU.
- Anything already in the graph that cannot run on the GPU (after switching **Runs on** or pasting nodes) stays in place, drawn in **grey** with a sentence explaining why. The card shows how many items do not run, and the **Problems** / diagnostics list names each one and jumps to it when clicked.
- **Signals and Signal pins** in Spawn or Update do not run on the GPU: the editor marks them as a warning, leaves out that Signal chain, and plays the rest of the effect. Nodes that write values (**Set Particle Custom Attribute**, **Particle Stage Output**, **Spring**, **Collide**) run every step using a **Condition** Bool input instead of Signal wires.
- **Outputs to the Effect Graph** (**Particle Output**) do not run on the GPU: they stop compilation with an error.
- **CPU-only stage nodes** (**Nearby Particles**, **Read Particle By ID**, **Loop Clock**, **Signal Capture**, **Previous Value**, **Follow Curve**, **Current Phase**, **Enum Branch Time**, **Debug Model**, **Debug Text**) do not run on the GPU. Nodes that read a **Point Set** or a **World Field** pick it by name on the node rather than by a wire changed at runtime.
- **Whole numbers (`Int` nodes)** are exact up to `16,777,216` on the GPU and rounded above that (on CPU they reach `2,147,483,647`). Noise **Seed** and **Octaves** must be fixed numbers rather than calculated per particle.
- **Render Graph on the GPU** has no noise nodes (**Curl Noise**, **Fbm**, **Gradient Noise**, **Turbulence**), no Random nodes, only **Time** (not **Delta Time**, **Effect Age**, **Instance Age**, or **Instance Normalized Age**), and no `Render Particle → ID`.

See [Particles](cpu-particles.md#speed) for how stages execute on the CPU.

## Inputs from the Effect Graph, and ages

Values from the Effect Graph reach a **Particle** card on the GPU through its input pins (`Scalar`, `Bool`, `Vector 3`, `Vector 4`), the same way as on the CPU, up to **22 numbers** per card across Spawn and Update. Wide values are packed first, a pin wired into both stages counts once, and an unwired pin uses its constant and takes none of that room. If a card exceeds 22 numbers, a diagnostic names the card.

**Effect Age**, **Instance Age**, **Instance Normalized Age**, and **Phase Time** can also be used directly inside Spawn and Update.

**Owner Discontinuity**, **Finish State**, **Quality Tier**, and **Scalability** work in Spawn, Update, and the Render Graph as on the CPU (see [Quality and platform limits](scalability.md#in-gpu-particles)).

## Large counts and capacity

Set **Particle capacity** on the **Particle** card (default `1,024`) and set birth counts in the **Emission** graph, just as on the CPU ([Emission](cpu-particles.md#emission-host-graph)). Capacity caps live GPU particle storage — it is not an emission rate. When the pool is full, both CPU and GPU particles drop newly requested births so switching **Runs on** keeps the same behaviour.

| Sample in `Assets/Samples` | What it demonstrates |
| --- | --- |
| `GpuCurlTurbulence.lfxproj` | Blue particle cloud shaped by **Curl Noise** and **Turbulence** (capacity `4,096`, `320`/s). Start here. |
| `GpuFluidVelocity.lfxproj` | Particles riding a **Fluid 2D** smoke solver's velocity and density fields. |
| `GpuCurl100k.lfxproj` | High-count Curl Noise (`100,000` capacity, `12,500`/s). Test load against your target GPU. |
| `GpuCollideDebris.lfxproj` | Embers bouncing on the ground and off a crate with **Collide Shape**, firing **Emit Event** on hard hits for a CPU flash ([Events](#gpu-events)). |
| `GpuFireworks.lfxproj` | Willow fireworks: GPU rockets die and each death spawns `96` GPU stars directly on the GPU ([Events](#gpu-events)). |

<span id="gpu-fluid-velocity"></span>

### Fluid velocity and World Field

In `GpuFluidVelocity.lfxproj`, the `Particles following fluid` **Particle** card reads `Fluid 2D smoke`'s **velocity** and **density** from the scope's [Local Field](local-field.md#read-a-field-from-gpu-particles) graph via **World Field** in Update. Its Flow also starts with a **Local Field** card showing which local fields the particle can read. Outside the fluid bounds, velocity and density read zero; the fluid runs before the particles in the same frame. See [Drive another GPU particle system](fluid.md#drive-another-gpu-particle-system).

A **World Field** node also has a **Position** pin on both the CPU and the GPU, so you can sample a field at any computed position instead of the particle's current position. Turn on **Write to World Field** on the **Particle** card so other effects' World Field graphs can collect its GPU particles.

## Collisions

<a id="bounce-off-planes-spheres-and-boxes"></a>
### Collide Shape and CPU shape nodes {#bounce-off-planes-spheres-and-boxes-inner}

Use **Collide Plane**, **Collide Sphere**, **Collide Box**, or **Collide Shape** in Spawn or Update:

- **Collide Shape** picks **Shape** (**Plane**, **Sphere**, **Box**, **Inside Sphere**, **Inside Box**) and **Output** (**Position**, **Velocity**, or **Hit**) in the Inspector, giving the same math as **Collide Plane**, **Collide Sphere**, and **Collide Box** ([Collide with planes, spheres and boxes](cpu-particles.md#collide-with-planes-spheres-and-boxes)). Try `GpuCollideDebris.lfxproj`.
- Turn on **Radius from Size** and set **Size Factor** so the radius tracks half of the particle's smaller `Size` side automatically ([Radius from the size](cpu-particles.md#radius-from-the-size)).

### Collide Field (SDF Field and Scene Depth)

Use **Collide Field** in Spawn or Update on either CPU or GPU to bounce particles off a **Field** chosen by name:

- Choose an **SDF Field** (shapes or meshes, including off-screen geometry) or a **Scene Depth** field (geometry visible to the camera; see [Collide with the scene](fields.md#collide-with-the-scene-scene-depth)).
- Wire the moved **Position**, **Velocity**, **Radius (m)** (or turn on **Radius from Size** and set **Size Factor**), **Bounce** (`0–1`), and **Friction** (`0–1`); read back **Position**, **Velocity**, and **Hit** (`1` on contact steps, else `0`).

## Events: deaths and Emit Event {#gpu-events}

A GPU **Particle** card can feed [Event Points](point-sets.md#gpu-event-points). Particle deaths are recorded automatically when an **Events** Point Set reads the system; add **Emit Event** in Spawn or Update to record a particle at any other moment (when its input exceeds `0.5`, using the particle's state at the start of the step). GPU readers see events one frame later; CPU readers see them 2–3 frames later.

- **Spawn from hits:** wire **Hit** into **Emit Event**, and multiply **Lifetime** by `1 − Hit` if the particle should end on impact (`GpuCollideDebris.lfxproj` keeps its embers alive and spawns a CPU flash at hits).
- **Spawn on the GPU from GPU events:** in a second GPU **Particle** card's **Emission** graph, add **Point Set Count** (`Events so far`) × *K* into **Spawn requests**, then start each child in **Spawn** with **Point Set Sample** at `Index = Floor(Spawn Index ÷ K)`. Everything stays on the GPU one frame after the events (`GpuFireworks.lfxproj`). *K* is `1` to `1,024`; births beyond **Particle capacity** are dropped; GPU Constraints cannot be combined with GPU event spawning.

## Point Sets and Spawn shapes {#choose-the-initial-spawn-shape}

On a **Particle** card on the GPU, **Emit from Shape** (`New: Sphere`, `New: Box`, `New: Circle`, or a shape in the **Attribute Graph**) and the Point Set nodes (**Point Set Sample**, **Read Point Attributes**, **Point Set Info**) work the same as on the CPU ([Emit from a procedural mesh](cpu-particles.md#emit-from-a-procedural-mesh-point-sets)). The Point Set is chosen by name on the node rather than wired dynamically at runtime. Missing Point Set names fail compilation with a diagnostic naming the missing set. See [Emit from Shape](point-sets.md#emit-from-shape).

## Constraints {#gpu-constraints}

Ropes, chains, and cloth in **Connect** (**+ Add ▸ Topology** followed by **+ Add ▸ Constraint**, `InvMass`, optional `RestScale` and `Tension`, and **Constraint Solver** + **Constraint Shapes**) work the same on CPU and GPU; see [Constraint](constraint.md) and [Constraint Solver](constraints.md).

Limits when **Runs on** is **GPU**:

- At most **6 Constraints** per particle card, and **8 links** per particle per Constraint (keeping lowest partner IDs).
- At most **512 bytes** per particle: each Constraint uses `64` bytes, leaving the rest for your custom attributes.
- At most **8 topologies** per particle system across Ribbon renderers, Topology Points, and Constraint link topologies (each branch of a **Merge** counts as one topology, and counts again for each Constraint using it).
- Step cost per Constraint is `particles × 8 links × iterations × substeps`. Cannot be combined with GPU event spawning.

## Renderers and materials {#gpu-renderers-and-materials}

A **Particle** card uses the **same renderer cards** on both CPU and GPU: **Sprite Renderer**, **Model Renderer**, **Metaball Renderer**, **Ribbon Renderer**, **Decal Renderer**, and **Light Renderer** (under **Target** cards such as **Target: Framebuffer** or Render Texture slots; see [Render Target](render-targets.md)). A GPU card can have **no renderer** (for example, when only publishing to Event Points or World Field), **one, or many**.

Wire an **Engine Material** or **Procedural Material** to each card's `*card name: Material*` pin, and an **Engine Model** or **Procedural Model** to a Model card's `*card name: Model*` pin (textures belong inside the material, not on the card):

| Renderer card | Nothing on Material | Engine Material | Procedural Material |
| --- | --- | --- | --- |
| **Sprite Renderer** | Plain alpha-blended quad in particle color | Draws each quad with it; can read flipbook and Render Graph color ([Engine materials](engine-integration.md#engine-materials)) | Draws each quad with it |
| **Model Renderer** | Model's own materials (Engine Model) or white (Procedural Model) | Replaces Engine Model materials, or draws Procedural Model (slot 0) | Draws Procedural Model or every slot of Engine Model |
| **Metaball Renderer** | Built-in lit vertex-color surface | Draws the surface with it (Godot via `libera_metaball.gdshaderinc`) | Draws the surface with it |
| **Decal Renderer** | Decal box in particle color | Projects with an engine decal material ([Decal renderer](decal-renderer.md)) | Not allowed |
| **Ribbon Renderer** | Built-in white strip × point color × Tint | Turns strips into a camera-facing surface using one material ([Ribbon renderer](ribbon-renderer.md#ribbons-of-gpu-particles)) | Textures the strip and controls blending |
| **Light Renderer** | Takes no material | — | — |

- **GPU Ribbon capacity limits:** capacity `1` to `65,536`; for **Trail**, `capacity × trail points ≤ 2,097,152`; for **Spatial**, **Shortest Path**, **Neighbor Propagation**, and **Custom Topology**, capacity up to `8,192`.
- **Sorting and material bindings:** **Sort particles** ([Draw smoke back to front](cpu-particles.md#sort-particles)), **Particle values → Material** (not on Metaball), and **Window → Sprite Animation** (**Apply to selected node** / **Frame blending**) work as on the CPU.

## Standard modules, Graph Groups, and node packs

<a id="gpu-standard-modules"></a>
### Standard modules {#gpu-standard-modules-heading}

The [standard modules](cpu-particles.md#standard-modules) work in Spawn and Update on both CPU and GPU (`GpuStandardModules` runs the same modules side by side). **Spawn per Unit Distance** goes in **Emission**, and **Camera Offset** goes in the renderer's **Render Graph**.

<a id="gpu-graph-groups"></a>
### Graph Groups {#gpu-graph-groups-heading}

**Graph Groups** work in Spawn and Update on the GPU just as on the CPU ([Groups](groups.md)). A shared group from your library calculates its own compatibility header from its nodes (**Runs on: CPU and GPU / CPU only / GPU only**) and lists any limiting node; GPU cards hide CPU-only groups from the add search.

<a id="own-gpu-nodes"></a>
### Your own nodes (node packs) {#own-gpu-nodes-heading}

Nodes from a project node pack stand directly in Spawn and Update alongside built-in nodes, on the CPU and — when the node includes a GPU implementation — on the GPU: see [Your own nodes](node-packs.md).

* <a id="own-code-nodes"></a>[A node made by C# code](node-packs.md#own-code-nodes)
* <a id="own-nodes-cpu"></a>[The same node on CPU particles](node-packs.md#own-nodes-cpu)
* <a id="own-shader-nodes"></a>[A node with a shader function](node-packs.md#own-shader-nodes) (Godot and Unity)

## Random numbers and matrices {#random}

- **Random numbers:** CPU and GPU draw the same random sequences. A particle's **Seed** comes from the card's **Seed** (`0` to `16,777,215`, default `1`), its birth order, and the effect instance seed, combined with each Random node's **Node Seed** (`0` to `65,535`). Emitter shapes, Point Set sampling, and renderer seeds follow the same rule, so switching **Runs on** keeps the random look ([Looks that repeat, looks that vary](time-and-determinism.md#seeds)). Because the GPU computes in 32-bit floats while the CPU uses 64-bit in parts, long chaotic paths can drift slightly after many steps.
- **Matrices:** **Spread births when moving** ([Births along the way](cpu-particles.md#births-along-the-way)), **Emitter Input** (**Emitter Matrix**, **Delta Matrix**), **Owner Discontinuity**, **Decompose Transform**, **Transform Point**, and **Transform Direction** behave the same on CPU and GPU.

## Old `GPU Particle` files

Earlier projects had a separate **GPU Particle** card with its own text/kernel graphs. When you open one of those files, LIBERA FX converts its kernels automatically into ordinary **Spawn** and **Update** graphs on a **Particle** card with **Runs on** set to **GPU**. Already exported `.lfxp` packages do not change.

If any node or operator in an old project cannot be converted automatically, that part remains inside a **sealed card** with a message explaining why (`Could not be converted...`). The rest of the file still opens so you can inspect it, replace the sealed card (`Replace Node`), or remove it before exporting.

## MCP

- **`gpu_create_particle`** creates a **Particle** card with **Runs on** set to **GPU** (`runsOn = 1`).
- Use the ordinary **`libera_graph_*`** tools (`libera_graph_enter`, `libera_graph_set_parameter`, and so on) to edit its Spawn, Update, Emission, Connect, and renderer graphs, or to switch **Runs on** between CPU (`0`) and GPU (`1`).
- **`gpu_read_program`**, **`gpu_compile`**, **`gpu_export_source`**, and **`gpu_export_bundle`** show and export what the compiler makes from the card on the GPU (read/inspect only).
- **`gpu_apply_plan`** and **`gpu_open_workspace`** are for **Fluid 2D** and **Fluid 3D** nodes.

See [MCP Guide](mcp-guide.md) for the full tool reference.

## Compile, export, and verify in the engine

Compile and export as a `.lfxp` package just like on the CPU, and play it in a connected engine using an SDK from the same release ([Connect and deliver](production-workflow.md)).

## Next steps

- [Particles (stages, emission, modules, collisions, limits)](cpu-particles.md)
- [Connect to an engine and play the effect](production-workflow.md)
- [Check a missing preview or unexpected result](troubleshooting.md)
- [Look up a node](node-reference.md)
