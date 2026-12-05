---
layout: bilingual
title: CPU particles and emitters
lang: en
---

# CPU particles and emitters

Use **CPU Particle** to give each particle an initial position, motion, lifetime and Sprite appearance with ordinary graph nodes. Work through **Emission → Spawn → Update → Topology → Draw**.

<a id="emission-host-graph"></a>

## Emission host graph (CPU & GPU shared)

The **Emission** card opens a host-side graph shared by both **CPU Particle** and **GPU Particle** to combine continuous rate and event-driven bursts into `Spawn requests`:

- **Emission Start**: Sends `Then` once when the emitter scope starts (even if the initial requested count is `0`).
- **Burst**: Samples `Count` each time it receives `Emit` and adds it to `Requested total`, forwarding `Then` per event.
- **Emitter Context**: Reads the exact transform `Matrix` snapshot sent to the particle backend, along with `Previous matrix`, `Previous time`, and delta time from the previous completed simulation update (`Reset` clears both histories).
- **Previous Value**: Snapshots a host-side `Float`, `Vector2`/`Vector3`/`Vector4`, or `Matrix` value once per simulation time. Returns `Previous`, `Current snapshot`, and `Has previous`; `Reset` samples the current input again. This is host-side state, not per-particle GPU storage.
- **Group Input**: Any Group Input nodes placed inside **Emission** appear as input pins on the outer **CPU Particle** or **GPU Particle** node.

General Trail and Chain output is not supported. The private Unreal CPU profiles below are experimental and their rendering is unverified.
Private development-only CPU and GPU experiments use different execution policies and are not interchangeable. They do not enable normal Ribbon authoring, effect package export, or playback through the editor or MCP.

## Experimental shared CPU Ribbon and Sprite (Unreal)

This separate **Unreal-only experiment is unverified**: export, import, PIE, cooked playback and rendered pixels have not been tested. It uses one root CPU Particle and the same particles for a Ribbon (Chain or Trail, Single or Cross, with an optional width curve and wave) and a Sprite. Normal export and Unity/Godot playback are not supported.

1. Select the root **CPU Particle** and choose **Enable experimental CPU sequential Ribbon** in the Inspector. Choose Chain or Trail, Single or Cross, and optionally a width profile and wave, as for a Ribbon alone; set capacity to 1–256. External emitter inputs and child systems are unsupported.
2. Open the CPU Particle Flow, choose **+ Add Renderer**, and select **CPU Sprite Renderer** to have exactly two Sprite renderers. Their Inspector **Name** fields can distinguish them; duplicate names and later renaming do not change connections.
3. Back in the root graph, add **Experimental CPU Ribbon and Sprite**. Expand **Advanced** on the CPU Particle and connect the two distinct renderer outputs to its **Ribbon renderer** and **Sprite renderer** inputs. These explicit connections, not names or material wiring, select the roles. Save the project.
4. On the root CPU Particle, connect an **Engine Material** to the input named for the Ribbon renderer. Leave the Sprite renderer's material input unconnected to use the built-in CPU Sprite alpha/additive binding, or connect its own separate **Engine Material** there. In either case its texture is `builtin:white`; independent texture inputs and animation are unsupported. Register each used Engine Material's `material:0` under **View → Content → Resource identity**, with its actual Unreal project binding, and connect exactly one resource-identity capable Unreal editor.
5. Select the root CPU Particle and choose **File → Experimental CPU Ribbon and Sprite export…**. Choose a new local `.lfxp`; keep its same-stem `.lfxribbon.json` beside it. Invalid or ambiguous roles, unsupported settings and missing bindings fail instead of choosing a role or falling back. Export does not approve the artifact and cannot overwrite existing files.

For the limited PIE material preview, use the existing MaterialAuthority and project material mapping, import the package with its companion, assign Package and ProjectAuthority, and enable **Experimental PIE Authored Material Ribbon / PIE実素材リボン（実験）** on the Libra Effect Component. The built-in Sprite material needs the corresponding `builtin:cpu-particle-alpha` or `builtin:cpu-particle-additive` asset binding. An authored Sprite material needs its own Unreal binding, Surface domain, **Used with Instanced Static Meshes**, and a ready shader. The Ribbon uses the existing direct material contract; PIE does not grant cooked approval.

Cooked Game playback additionally requires the existing independent project, material, artifact and immutable-host approvals. Stop or detected invalidation retires both consumers, but same-epoch staging does **not** guarantee GPU-visual atomicity. The Sprite's material may not use alpha as opacity; PIE behavior and pixels remain unverified. Project history containing these connections requires format 25; group assets require format 16.

### Start from a topology (Topology card)

You can also start from the **Topology** card in the CPU or GPU Particle Flow instead of wiring renderer roles yourself. Everything here belongs to one particle system; sharing a topology between systems is not supported.

1. Select an unlocked particle system that has no topology yet, and choose **Create topology** on the Topology card. Enter a name (1–128 characters). This creates a topology *draft* with its own Topology ID.
2. If the system already has a Sprite, choose **Add Ribbon sharing the Sprite particles (experimental)**. If it already has a Ribbon, choose **Add Sprite sharing the Ribbon particles (experimental)**. The draft's Topology ID and name move to the new shared topology in the same undoable step, and the existing renderer is kept. Adding requires exactly one Sprite Draw in an editable system. A new CPU draft starts as default Chain; a draft left by removing a Ribbon restores its settings.
3. A draft cannot be exported or played; export fails and names it. Choose **Delete topology draft** to return to the original renderer.

Removing a renderer returns its topology to a draft with the same ID. CPU: **Remove Ribbon (keep topology draft)** retains Chain/Trail, Single/Cross, width profile and wave; adding the Ribbon again restores those settings. Reconnect the new Ribbon's material input. GPU: removing the shared Sprite also retains the topology as a draft. Drafts cannot be exported. A retained CPU profile, wave or Trail requires project format 27 and group asset format 18, including when retained in project history. All of these steps can be undone. Playback remains unverified.

## Experimental CPU Ribbon inside a Spawnable (Unreal)

This **Unreal-only experiment is unbuilt and unverified**: export, import, PIE, cooked playback and rendered pixels have not been tested. Every live instance of one Spawnable draws its own Chain Ribbon from its own particles; a Ribbon never connects particles of different instances.

1. Place a **Spawnable** for the Ribbon and start it as usual, for example from the root **On Start**, from another Spawnable, or through destroy or signal routes. The Ribbon's Spawnable may be nested inside other Spawnables. Ordinary Spawnable behaviour is kept: nested Spawnables, Delay, root **On Destroy**, and destroy and signal routes are allowed. Only the Ribbon's Spawnable may contain particles or renderers; ordinary Graph Groups, group assets, other particle systems and Game I/O are rejected anywhere in the effect.
2. Inside the Spawnable, place one **CPU Particle** with one Sprite Draw, Input Material, Spawn and Update, and enable its CPU Ribbon source in the Inspector. Chain or per-particle Trail, Single or Cross, a width curve and a width wave are supported. Each instance has its own Ribbon owner and Trail history, and its wave uses that instance's age, so every instance starts at its own spawn phase. Shared Sprite can be edited but cannot be exported.
3. Connect an **Engine Material** inside the same Spawnable to the CPU Particle's material input, and register that material for this Spawnable under **View → Content → Resource identity**.
4. Select the CPU Particle and choose **Export experimental Spawnable CPU Ribbon…** in the Inspector. Keep the same-stem `.lfxribbon.json` beside the `.lfxp`. Unsupported shapes fail with a message; nothing falls back to Sprites.
5. In Unreal, import it with the existing CPU Ribbon material authority and approvals. Set **Max Active Per Template** to 1–32. For nested Spawnables, the companion's material scope names the Spawnable chain from the root down to the Ribbon's Spawnable, and import checks it against the package. Increase **Event Capacity** if many instances start or end in one frame; an overflowing event queue stops playback with an error.

To give each instance its own values, such as a start position, add a **Spawnable input** (Capture or Live) and connect it, directly or through built-in math nodes inside the Spawnable, to a **Particle Input Float**, **Bool**, **Vector3** or **Vector4** placed in the Spawn or Update stage. Each instance reads its own captured or live value at the start of every particle step; positions are in effect space. Particle Input Signal and Mesh, particle outputs, Game I/O and connections to the system's emission or rate inputs are rejected at export.

An instance's Ribbon ends when that instance retires; its last frame is drawn before it is removed. Retirement, including instances started by routes and those ending in the same frame, goes through the same per-instance cleanup as other Spawnables, so destroy routes and outputs still run. **Request Natural End** ends the root gracefully: root On Destroy and its routes run, and the remaining instances keep drawing until they finish. **Stop** is immediate and does not run On Destroy. Unity and Godot playback are not available yet.

**Ribbon + Sprite inside a Spawnable (unbuilt, unverified).** As in the root flow, a second Sprite Draw in the same CPU Particle can draw the Ribbon's own particles. The Ribbon keeps any of its shapes (Chain or Trail, Single or Cross, width curve and wave), with a CPU system capacity of 1–256 particles. The Sprite uses the builtin white Sprite or its own Engine Material in the same Spawnable, registered for the same Spawnable path. Every instance's Sprite particles come from the same frame as its Ribbon, so death, **Stop** and On Destroy remove both together. All live instances share one Sprite batch, sized when playback starts for 256 particles per instance at **Max Active Per Template** × 2 (instances ending in the same frame), for example 16,384 particles at 32. A larger **Max Active Per Template** costs more memory; if that size exceeds the fixed memory budget, playback does not start and a message is shown. If a frame ever needs more, both draws stop with a message rather than dropping particles.

<a id="experimental-multi-system-cpu-ribbon-effect-unreal-not-yet-available"></a>

## Experimental multi-system CPU Ribbon effect (Unreal)

**Source-connected, unbuilt and unverified.** One effect can contain 1–8 CPU Ribbon systems, at the root and in Spawnables at any depth, each with its own Topology UUID, Ribbon (any shape) and optional shared Sprite. Select a CPU Ribbon and choose **Export experimental Ribbon effect…** in the Inspector; export collects the whole document without choosing a runtime instance. One connected Unreal resource-identity peer and scoped material bindings are required. The source implementation advances all systems from one effect clock and removes every Ribbon and Sprite if any system fails. Every CPU system must be listed. A CPU-only effect writes package schema 18; GPU Ribbon systems make it a mixed effect (below). Game I/O, Graph Groups, group assets and fluids (including GPU Fluid2D) are rejected, never ignored.

Before import, create an empty `LibraRibbonMaterialAuthority` for each distinct Ribbon material resource ID. In Unreal, choose **Prepare unapproved mapping from CPU Ribbon effect...**, select the `.lfxp` and choose the matching Topology, system and renderer from the list. Review the material and dependencies, explicitly select the CPU direct contract and save the authority; the assistant does not approve it. Import the `.lfxp` with its same-stem `.lfxribbon.json` (version 2). Import checks every entry and requires its material authority. The project owner separately approves every entry against the same independently verified artifact digest and approves the immutable cooked host: in the imported asset's Details, select the project authority and the separately trusted `.lfxp`, then choose **Register owner-trusted CPU Ribbon artifact...**. For an effect this registers all CPU entries together and replaces earlier approvals of that asset; on the Libra Effect Component, **Use matching approved project** only accepts a project that approves every entry. Playback supports cooked Game and the explicit **Experimental PIE Authored Material Ribbon** preview (using the imported material authorities without cooked artifact approval); Unity and Godot playback are not available.

### Mixed CPU/GPU Ribbon effect (experimental)

**Source-connected, unbuilt and unverified.** When the effect also contains GPU Ribbon systems, the same **Export experimental Ribbon effect…** writes package schema 19 with a version 3 CPU companion, a GPU prototype index and every GPU prototype. The Unreal reader, import and Component playback are connected in source: one effect clock and Stop drive both halves, Host lifecycle events are applied to the GPU systems before callbacks, GPU scopes whose CPU scope no longer exists are retired at each boundary, and any CPU or GPU failure removes both. Use the same CPU entry/material setup above plus a separately approved carrier and companion for each GPU Ribbon. The CPU companion binds the complete package and the index by digest; export never grants approval. The intended scope is experimental Unreal 5.8 DX12 cooked Game, with root and Spawnable systems. Forcing one child instance (Force Terminate Scope on a Spawnable CPU Ribbon, a CPU-only multi-system effect or a mixed effect) is connected in source as a boundary frame that does not advance time, also while paused: the instance and its descendants disappear from the CPU and GPU halves together, the root and siblings keep playing, GPU systems neither simulate nor consume Burst counts in that frame, and the ForceTerminated callbacks follow. A Force from inside **On Host Event** returns Busy; a target that has already retired returns Invalid Handle and playback continues. Each frame draws at most 128 Ribbon streams, counted as root entries plus Spawnable entries × 2 × **Max Active Per Template**; Play rejects a larger budget. GPU actual-material PIE, Local space, fluids and nonempty procedural resources are unsupported, and Large World Coordinates precision is not guaranteed for GPU systems. Build, playback and pixels are unverified.

## Experimental CPU Sprite alpha topology (Unreal)

This separate private package is source-connected but **not built or engine-verified**. Select the sole root CPU Particle, with one Sprite Draw, Input Material, Spawn and Update. Set capacity to 1–256 and warmup to 0; the material is `builtin:white`. Stages require child graphs and cannot contain boundary I/O, Game I/O, nested or project nodes. GPU, Mesh, multiple systems/draws and other configurations are rejected. Sprite is billboarded, Alpha or Additive, without animation or matrix; draw scale must be positive and representable as a float.

In the Inspector under **Experimental CPU Sprite alpha topology**, explicitly choose **Chain direction**, **Aggregation**, **No neighbours**, **Include this particle**, and **Work budget (1–65792)**, then choose **Apply and enable alpha replacement**. This opt-in replaces Sprite instance alpha with the relation-1 aggregation of particle alpha in the private package; it does not change particle state. Removal, undo and redo are supported. Normal export is blocked while enabled. The setting and history require project format 24; group format 15. To export, select the system and choose **Export private Unreal Sprite package**, using a new local `.lfxp` path. Export validates the profile and does not overwrite; failure can leave an incomplete new file.

Unreal's normal `.lfxp` importer creates a `LibraSpawnableAsset`; assign it to the component's Package and Play. Bind `builtin:cpu-particle-alpha` or `builtin:cpu-particle-additive` to a matching two-sided material with InstancedStaticMeshes usage and a Texture parameter. Instance custom data index 3 carries alpha; the material may not use it as opacity, and direct pixel-stage access is not established for this primitive. A vertex interpolator and real-RHI validation are necessary to investigate that path; they are not a guarantee. Additive emissive may also ignore alpha. Neither actual pixels nor opacity are verified.

Legacy event delivery rejects multiple events per frame. The private single-consumer PullBatch opt-in requires AutoPlay off and registration before Play; a pending batch makes advance, stop and restart Busy. Take accepts the entire ordered batch, not external side effects. Notifications are polling hints; explicit abandonment and teardown can lose events, and operation failure has unknown loss scope. Loss status remains pending until taken, and destruction does not guarantee persistence. CPU events and render-thread/GPU publication are not atomic.

For the unverified UE PIE vertex-color diagnostic, select a root CPU Particle and choose **Enable experimental CPU sequential Ribbon** in the Inspector. Choose Chain (birth-ordered living particles) or Trail (each particle's captured positions), Single or Cross, and optionally width curve and wave; changes are undoable. Connect one Engine Material to the CPU input, register its real project material mapping, and connect exactly one resource-identity capable Unreal editor. Save the project, keep the particle selected and choose **Create Unreal color test…** in the Inspector (also available from File). Choose a new local filename. The test uses Y up, stretch UV and effect-local space; RGBA must be in [0,1]. It does not show material or textures, and normal export remains blocked.

Keep the resulting `.lfxp` and same-name `.lfxribbon.json` together. In Unreal choose **Window → Import experimental CPU Ribbon PIE color-only diagnostic...**, select the `.lfxp` (not the project or companion), then choose the new Unreal asset's destination. The companion is read automatically. If saving fails, choose another new name and check for a conflicting payload, companion or `.ribbon-*.partial`; do not delete files belonging to others. Unsupported graph features and capacity overflow fail instead of falling back. Import and rendering are not verified.

In Unreal, assign the imported diagnostic asset to a Libra Effect Component and opt in to its experimental PIE preview. Start PIE, eject, select the actual PIE actor and component, and use **Use registered project identity for this PIE instance** followed by **Play / restart PIE vertex-color diagnostic** in Details. Stop and reimport are separate actions; reimport stops playback, retains the previous bytes and path on failure, and requires an explicit new Play. Save the asset explicitly after a successful reimport. The status and banner describe a diagnostic, not material playback.

A separate **Experimental CPU / GPU Ribbon material export (unverified)…** File command writes an experimental CPU `.lfxp` and companion, not a PIE color diagnostic or normal export. Select one root CPU Particle with one renderer and one Engine Material and connect one Unreal editor with the real project material binding. Keep the explicit CPU source for Single, Cross, Trail or a width profile; a draft-free legacy Single is also accepted. Remove other topology drafts. Relation is fixed to 1; unsupported profiles fail, and files are never overwritten. CPU has a separate opt-in PIE authored-material preview; cooked playback requires independent artifact, project, material and host approval. GPU material playback remains cooked-only. Neither export nor the companion grants approval. All playback is unverified.

External Emitter Rate is not supported by this CPU Ribbon profile; use the CPU Particle's default rate. In the authored-material PIE preview, deactivating the Libra Effect Component stops playback and removes its mesh, including while paused. Activate and Play again to restart. This behavior is source-only and unverified.

The CPU source Inspector's **Width along each path** edits particle width scale and distance keys. Distance runs from 0 to 1 independently for each path or branch after breaks. The width is particle size X × scale × max(0, curve); zero is allowed. Add 1–32 ordered keys with values from 0 to 1,000,000 and select Constant, Linear or Cubic per key. Slopes and weights are available through MCP; outside the first/last key the endpoint value is used. Width scale is 0–10,000. The fixed resolution samples at least once per edge and at most 1/16 normalized distance per step, so sharp changes and individual keys are not guaranteed to be sampled. Overflow stops the profile rather than displaying stale geometry. UE limits include 256 original points, 512 prepared points, 10,240 vertices and 30,720 indices; other scope limits also apply. General Trail/Chain output is not supported; the separate GPU profile is also experimental and unverified. The PIE color diagnostic is vertex-color only; the authored-material PIE preview requires a separate opt-in. Projects with this setting, including history, use at least format 19; group assets use at least format 10. Engine behavior remains unverified.

**Enable width wave** explicitly multiplies that width by max(0, 1 + amplitude × sin(2π × (cycles per path × normalized distance − cycles per second × root effect time + phase))). Amplitude is 0–1, cycles per path 0–2, speed −10–10 and initial phase 0–1 cycles; positive speed travels from start to end. Zero width is supported; center, color and UV remain unchanged. The wave uses captured root effect time; inside a Spawnable it uses each instance's age (time since that instance spawned). Pause and restart behavior are unverified and seeking is unsupported. Fixed distance sampling does not guarantee wave fidelity. Removing the profile and wave restores the legacy unit-width source. The PIE color diagnostic uses private schema 9; authored-material preview and independently approved cooked material use schema 8. Projects with wave in graph or history require format 21; group assets require format 12.

CPU Cross without a width profile uses at most 256 points, 1,024 vertices and 3,072 indices in this UE profile; other path and journal limits still apply and overflow fails closed. These limits do not establish parity with Unity or Godot, and performance has not been measured.

For this experiment, use a root graph containing only **CPU Particle** and **Engine Material**, connected from Material to the CPU container's material input. Keep the CPU container's default Spawn, Update, Sprite Draw and Particle Input Material structure and its material connection; Sprite Draw is checked during lowering, not drawn as a sprite by this experiment. Set **Default particles / second** on the CPU Particle instead of connecting an external emitter. Extra root nodes, stage inputs/outputs, nested scopes and project-defined stage nodes are rejected. Only the built-in operations accepted by the native runtime can play; editor export is not proof of that acceptance.

In **View → Content → Resource identity**, select the connected Unreal editor and **Read project identity**. Under **Explicit resource binding**, enter a LIBERA resource name, select kind `material`, provide the actual Unreal object binding, select the **Engine Material** node and `material:0`, then choose **Register and assign selected location**. The registration probes the real binding and is undoable; it does not approve the material or cooked host. Save the project, select the root CPU Particle and use the experimental material export above. Keep the `.lfxp` and same-base `.lfxribbon.json` together for Unreal import. This path does not support standard transparent sorting.

For the unverified CPU PIE authored-material preview, create a MaterialAuthority and use **Prepare unapproved mapping from CPU Ribbon .lfxp...**. The populated mapping is not approval: an owner must review the base material and dependencies, select the CPU direct contract and save. This contract requires a Surface, Unlit, Translucent base UMaterial using vertex RGBA and UV0. Initialize a ProjectAuthority from the registered project, and import the `.lfxp` with its same-stem companion through Unreal's normal importer using that existing material mapping. Assign the imported Package and project authority to a Libra Effect Component. Under **Libra Runtime → Private Ribbon**, enable **Experimental PIE Authored Material Ribbon / PIE実素材リボン（実験）** (off by default), then start PIE with Auto Play or use the existing Play / Stop controls. PIE uses the existing material authority and project material mapping; it does not require the separate cooked artifact and immutable-host approvals. It is not the color-only diagnostic or shipping approval.

The PIE path is root-only and uses one transient UE procedural mesh per effect, with non-sRGB linear 8-bit RGBA and UV0. It has no collision or shadows. Matching topology uses UE's vertex update; changed topology rebuilds the section. Shear is unsupported and stops playback; material StateId, asset or mapping changes and internal mesh/material replacement or unregister also stop it. Reimport after material or mapping changes. Normal Host events are used; check `LastError` and `LastResult` on failure. Rendering, controls, behavior and performance have not been verified in UE.

For cooked playback, explicitly register the imported source against a separately trusted `.lfxp` at a different path and meet the existing independent project, material, artifact and immutable-host approvals. Matching bytes are not proof of provenance; host approval is not automatic. The PIE exception does not weaken cooked restrictions. UE cooked playback and pixels remain unverified.
The old version-1 experimental Trail/Chain drafts can be created or changed only through MCP; they are separate from the private UE CPU Trail below. A draft on either particle type blocks whole-effect compilation and package export; a GPU particle draft also blocks that particle's GPU source export. To remove one, select the particle in its containing graph and choose **Remove Trail / Chain draft** in the Inspector (or in GPU Flow). This removal can be undone; unlock the workspace, node and parameter if the button is disabled. MCP can also remove it with `libera_graph_set_particle_topology`, the particle's `nodeId` and `draft: null`. See the [MCP guide](mcp-guide.md).

When package export is blocked, the status names the first affected particle and any containing groups. Open the groups in that order to find it; retry export after removal to check for other drafts.

For a guided example, start with [Make a fountain](first-fountain.md). This page explains the editing stages and the settings you can change.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Follow the five editor views

These are real editor captures of an isolated example, not engine-rendered
particles. Open an image at full size to read the pins and Inspector fields.

### 1. Parent graph: set emission

Select **CPU Particle** and set **Default particles / second**, capacity, seed,
initial burst and queue capacity in its Inspector. For triggered bursts, connect
a Signal to **Burst** and set or connect **Burst count**. CPU Particle no longer
has an **Emitted total** input.

The following older capture shows the removed **Emitted total** connection; use
it only as a reference for the Inspector layout.

[![Older parent graph capture with the CPU Particle Inspector](images/editor/cpu-particles-root-en.png)](images/editor/cpu-particles-root-en.png)

### 2. Inside CPU Particle: choose the editing scope

Open CPU Particle to find the **Spawn → Update → Draw** Flow cards, matching the
GPU overview's stage-oriented presentation. Use **Open stage graph** on Spawn
or Update; use **Edit draw settings** on Draw for the existing Inspector.
This is a fixed simulation-phase order, not Signal connections, a live trace,
or support for arbitrary extra passes. Property and Signal wiring remains free
inside the ordinary CPU stage graphs. **Flow notes** retains existing comments
and lets you add/edit notes through normal undo history.

[![CPU Particle Flow with Spawn, Update and Draw cards](images/editor/cpu-particles-stages-en.png)](images/editor/cpu-particles-stages-en.png)

### 3. Spawn: set initial values once

The initial **CPU Stage Event** chain in a new **CPU Particle** sets position
(**Emitter Sphere**), velocity `(0,1,0)`, life `1.5`, size `(0.16, 0.16)`, and
color so newly placed containers emit radial-glow particles right away. Select
any setter to adjust its values in the Inspector, or chain additional setters
along the orange Signal wire. Merely placing an unconnected setter does not execute it.

[![Spawn child graph and the initial velocity Inspector](images/editor/cpu-particles-spawn-en.png)](images/editor/cpu-particles-spawn-en.png)

### 4. Update: move each living particle

**CPU Stage Event → Integrate Motion** runs for each living particle at each
simulation step (`position += velocity * stepDelta`). Add **Gravity Force**,
**Drag**, **Vortex Force**, or **Radial Velocity** modules before
**Integrate Motion** to shape motion without manual math nodes. Breadcrumbs at the
top show that you are editing the Update child graph.

[![Update child graph with Move Particle and its Inspector](images/editor/cpu-particles-update-en.png)](images/editor/cpu-particles-update-en.png)

### 5. Sprite Draw: choose appearance for the entire pool

Return to Flow and choose **Edit draw settings** on **Draw**. The Inspector shows
the texture, Alpha/Additive blend mode and draw scale. `builtin:white` selects
the built-in white texture explicitly; it is not an unresolved asset fallback.
This screen configures rendering but does not display engine playback.

[![Draw selected in CPU Flow, showing texture and blend settings](images/editor/cpu-particles-draw-en.png)](images/editor/cpu-particles-draw-en.png)

### Does ordinary Draw create more MeshComponents?

The effect host owns native rendering data and compatible batches. Unity uses
direct drawing, Unreal native primitives/proxies, and Godot RenderingServer
instances. The effect-level playback Component/Node remains.

Removing scene components does not remove mesh/material resources or guarantee
one draw call. Different materials, shader parameters and transparent ordering
can require separate submissions. Particle data, CPU work, memory, overdraw and
transfer costs still scale with the content. See the
[engine rendering boundary](engine-integration.md#rendering) for the adapter-specific details.

## Authoring a moving Sprite cloud

Add **CPU Particle** from **CPU Particles**, open it, then open its **Spawn** or
**Update** child graph. These are ordinary CPU graphs, not GPU-language kernels.
They retain normal node UUIDs, connections, parameters, graph history, copy/paste
and document persistence. Navigation does not itself add an undo step.
Flow projects the existing stage identities without migrating the graph format:
old projects, nested edits, boundary ports and undo branches keep their data.

The initial Spawn graph sets position (**Emitter Sphere**), velocity `(0,1,0)`,
life `1.5`, size `(0.16, 0.16)`, and white color; the initial Update graph
connects **CPU Stage Event → Integrate Motion**. Change initial attributes in
Spawn with Signal setters. In Update, insert force/drag modules or setters before
**Integrate Motion** (`position += velocity * stepDelta`).

Attribute readers sample the stage's input state; they are not implicit live
memory reads after each setter. **Particle Step Delta** exposes the simulation
substep (zero at birth); the ordinary Frame Delta node retains the host game-frame
delta. Spawn executes once, and Update executes once per
positive simulation step (also once with delta zero at birth). A particle whose
age reaches its life is removed before that step's Update.

The sibling **CPU Sprite Renderer** renders the pool as a batch, not one
engine actor/component per particle. Select a texture explicitly (`builtin:white`
is an explicit built-in resource), Alpha/Additive and positive draw scale.
Position and XY size are effect-local; draw scale affects both. Unity directly submits a reusable combined mesh per emitter, Unreal uses
native instanced primitives, and Godot bulk-uploads MultiMesh data through
RenderingServer RIDs. There is no per-particle scene object. Per-particle RGBA
and XY size are retained; there is no per-particle transparent sorting. Use matching editor and SDK versions.

Unreal requires the instanced-RGBA Sprite material documented in its adapter
`USAGE.txt`; that material is **not supplied** by this implementation. A missing
or incompatible material fails visibly instead of rendering a placeholder.

## Emission and deterministic shapes

Set capacity, system UInt32 seed, default rate and initial burst on CPU Particle.
Its **Burst** Signal and **Burst count** input provide triggered bursts; the
container does not accept a cumulative **Emitted total** input.

* **Emitter Rate** accumulates particles/second, carrying fractional counts; its
  cumulative output is not a continuous-emission input on CPU Particle.
* **Emitter Burst** accepts ordinary Signals and adds its fixed count to its
  cumulative output; use CPU Particle's own Burst inputs for triggered bursts.
* **Emitter Box / Sphere / Circle**: Sample box extents, sphere volume, or XY circumference, and expose both **Position** and outward **Normal** outputs so radial velocity or orientation can be wired directly.
* **Emitter Input**: Exposes **Emitter Matrix**, **Delta Matrix**, **Effect Time**, **Seed**, **Rate**, and **Capacity** inside Spawn/Update.
* **Mesh Surface & Mesh Vertex**: Sample a connected **Procedural Model**'s surface (**Mesh Surface Position / Normal / UV / Color**, with optional **Triangle** index `-1` for area-weighted random or `>= 0` for a specific triangle) or vertices (**Mesh Vertex Position / Normal / UV / Color**, with optional **Vertex** index `-1` for random or `>= 0` for a specific vertex).
* **Standard Modules**: Ready-to-use group modules for Spawn/Update: **Normalize Age**, **Drag**, **Gravity Force**, **Vortex Force**, and **Radial Velocity**, paired with **Integrate Motion** (`velocity += acceleration * stepDelta; position += velocity * stepDelta`).

To follow a moving emitter, connect a transform to **CPU Particle → Emitter
Matrix**, then connect **Emitter Input → Delta Matrix** to a Matrix input in
Update, such as **Transform Point → Matrix**. It represents the current emitter
matrix multiplied by the inverse of the previous simulation step's matrix. On
the first step, or when Emitter Matrix is unconnected, the delta is identity.
If the previous matrix is singular, the current runtime falls back to identity.
The existing **Follow Emitter** module uses this output. Old projects using
Emitter Delta Row nodes remain readable; for individual rows, connect **Delta
Matrix** to **Break Matrix → Matrix** and use the matching Row output.
Existing connections are not changed automatically.

Shape sampling uses system seed plus stable particle ID, never a global RNG.
Particle ID and Seed outputs also connect to the deterministic Random family
SampleIndex/Seed inputs. IDs are monotonic nonzero UInt32 values within an effect
playback and are never reused when a pool slot is recycled. Exhaustion is an error.
Results are deterministic for the same graph, seed and simulation-step sequence;
arbitrary frame partitions are not promised to produce identical trajectories.

## Emit from a procedural mesh

CPU particles can start on the surface of a **Procedural Model**. You can build
the emitter shape entirely inside the tool, without importing an engine mesh.

1. Add **Procedural Model** and **CPU Particle** to the parent graph. Set the
   model's shape, for example Sphere, in its Inspector or Flow.
2. Connect the model's output to **CPU Particle → Emitter Mesh**.
3. Open **CPU Particle → Spawn**. Connect **Mesh Surface Position → Position**
   to **Set Particle Position → Position**.
4. Connect **CPU Stage Event** to **Set Particle Position** so the setter runs
   for each new particle. Chain other initial setters after it.
5. To launch particles away from the surface, multiply **Mesh Surface Normal**
   by a speed and feed it to **Set Particle Velocity** in that Signal chain.
6. Set an initial burst or emission rate, choose the Sprite Draw appearance,
   and play the effect in the target engine. New particles should appear on
   the shape and move outward along its normals.

The `CpuMeshSurface` sample demonstrates the position and normal connections.
**Mesh Surface UV** and **Mesh Surface Color** read the same sampled surface
point. Color reads the mesh's vertex color; it does not automatically sample
an image texture. Use **Emitter Matrix** on CPU Particle to place the emitter.

A time-varying procedural mesh is evaluated before sampling. Newly born
particles use its current surface; existing particles keep their simulated
state rather than attaching to the mesh. This path is for **CPU particles and
procedural meshes**. External engine Static Mesh, Skinned/Skeletal Mesh and
GPU mesh emission are not provided by this implementation.

Updated native integrations also support this emitter in prepared host pools
and shared simulation, including inside nested Spawnables. See
[prepared playback and shared simulation](engine-integration.md#prepared-playback).
Use matching editor and engine SDK releases.

## Ordinary Property and Signal boundaries

Inside either stage, add named Particle Input/Output Float, Vector3 or Vector4
nodes. These become container pins. Other numeric types can use explicit ordinary
CPU conversions; Matrix/Int32/Color/Vector2 boundary specializations are not
provided yet. CPU arithmetic, comparisons, Signal capture and ordinary supported
custom nodes remain VM nodes with per-particle state.

Input Properties are copied once per system step and shared consistently by all
particles in that step. Spawn inputs are capture-at-birth; Update inputs are live.
Put **Particle Input Signal** in **Update**. Each outer arrival is a bounded FIFO
message broadcast to all particles processed by the next step (including births
in that step). Spawn is not an ongoing external event scope.

Output Properties and Signals enqueue identity-bearing messages:

```
systemId, nodeId, particleId, time, kind, width, values[4]
```

They survive death in the same step. External code reads them using
`SpawnableHost::popCpuParticleEvent`, the matching C ABI, or the adapters' exposed
event-drain API. **Consumers must drain this bounded queue**; capacity exhaustion
returns an error, never silently drops messages. No engine SDK callback runs on
the simulation worker.

Connecting many particles to a single outer Property is rejected unless the
container explicitly selects `outputReduction = LastById`. This chooses the
highest particle ID, not arbitrary slot/evaluation order. Such reductions and
outer Signal routes are delivered on the following simulation step. Read the
scoped event API when every individual value/identity matters. Feedback is
therefore queued rather than recursively re-entering the particle VM.

## React to nearby particles

Place **Nearby Particles** in Spawn or Update to make a particle respond to
other live particles of the same CPU Particle, for example to push a dust puff
away from its crowd or to fade sparks that cluster. Set **Radius** (or connect a
Float) and use the outputs:

* **Count** and **Found**: how many other particles are strictly closer than Radius.
* **Nearest ID** and **Nearest Distance**: the closest particle (ties choose the
  lower ID). Connect Nearest ID to **Read Particle By ID** to read its attributes.
  Its **Found** output is a Bool you can connect to Bool inputs: true for a live
  particle, false when there is no neighbor (ID 0) or the ID is not alive, in
  which case the other outputs are 0.
  With no neighbor, Nearest ID is 0 and Nearest Distance equals Radius.
* **Center**: average neighbor position, or this particle's position if none.
  Subtract it from Position for a simple separation direction.
* **Complete**: false when **Search Limit** (default 256, 1–65536) was reached.
  Results then cover only the examined particles; raise the limit or reduce Radius.

Every query in a step reads the same step-start snapshot, so the result does not
depend on particle order and positions written earlier in the step are not seen.
The particle itself is never counted. Each query visits at most Search Limit
cells and particles. Effects that do not use the node pay nothing; a system that
uses it copies its live positions once per step and keeps that stage on the
non-batched update path. The node runs in the shared C++ runtime with no
engine-specific code, so Unity, Unreal and Godot use the same implementation.
This release has not yet been built, tested or observed in any engine. It is not
available in GPU Particle stages.

## Experimental: place particles along their birth path

**Particle Path Position (Experimental)** works in the Update stage of a CPU Particle and is rejected in Spawn. It is unbuilt and not yet verified in any engine.

Particles form segments in birth order. A new particle links to the one born just before it only while that particle is alive; a death breaks the path and its neighbors are never reconnected. Segments are read from the live particles at the start of each step, so a particle spawned in this step reports **On Path** false until the next step.

* **Index** and **Segment Count**: order within the segment, oldest first (0).
* **Normalized Position**: Index / (Segment Count − 1), or 0 for a single particle.
* **Distance Along Segment** and **Segment Length**: summed straight lines between neighbors in simulation space.
* **Previous ID**, **Next ID** and **Segment ID**: neighbor and segment IDs (0 at an end) that can feed **Read Particle By ID**.

Systems that do not use the node pay nothing. It runs in the shared C++ runtime and is not available in GPU Particle stages.

## React to a ribbon (Ribbon Field)

**Ribbon Field** lets a particle read how close it is to a ribbon formed by **another** CPU Particle system in the same scope, for example to make sparks glow while they drift near a stream. Try the `CpuRibbonGlow` sample.

1. In the node's inspector, enter the name of the source CPU Particle system in **Ribbon particle system**. Its live particles, joined in birth order, form the ribbon. A gap in birth order (a particle that died inside the chain) splits the ribbon instead of reconnecting across it.
2. Set **Radius** or connect a Float.
3. Use the outputs:
   * **Influence**: 1 on the ribbon, falling to 0 at Radius. Multiply it into Color or opacity for a glow.
   * **Inside**: 1 within Radius, otherwise 0.
   * **Distance**: distance to the nearest point on the ribbon; Radius when outside.
   * **Position Along Ribbon**: 0 at the oldest particle to 1 at the newest.

Every system reads the ribbon as it was at the start of the frame, whatever the order of the systems, so the result does not depend on which system updates first. A system cannot read its own ribbon; a missing or ambiguous name is a compile error. Work per particle is bounded: a query that would examine more than 4,096 ribbon segments stops the effect with an error instead of stalling the frame. Effects that do not use the node pay nothing. It runs in the shared C++ runtime for Unity, Unreal and Godot and has not yet been observed in an engine. GPU Particle stages do not support it yet.

## Spawnable ownership

CPU systems may live inside Spawnable Groups, including nested Spawnables.
Each dynamic instance owns independent particles, event queues and render batches.
Capture/Live reads the immediate parent instance, not the effect root or another
instance of the same template. A scope's Life Time stops its emission; existing
particles, descendants and scheduled work keep it alive until they finish.
Forcing a parent clears its subtree, not unrelated siblings.

The original CPU event-pop APIs remain root-only. For children, supply the
container GUID and native instance ID to Unity/Unreal `PopScopedCpuParticleEvent`,
Godot `pop_scoped_cpu_particle_event`, or the native scoped CPU API. Unread events
remain available under their original scope after natural retirement; explicit
Stop/restart discards them.

## Animate a texture sheet (Flipbook)

### Use an animation made in the Sprite editor

CPU particles can use the Sprite editor's
arbitrary cells, frame order, individual frame durations, playback range and
loop settings. Layered compositions also retain visible-part order and each
part's position, rotation and scale keys.

1. Open **Window → Sprite Animation**, select the source texture, and edit its
   cells and timeline. Add parts when building a composition.
2. Select the destination **CPU Particle** in the same graph, or select its
   **Draw** node in Flow, then click **Apply to selected node** in the Sprite editor.
   You do not need to create a separate Sprite Draw node or write JSON.
3. Play the effect. Each newborn particle starts its own animation clock; an
   effect's pause/slow motion also pauses/slows that clock. Non-looping clips
   hold their last frame while the particle remains alive.
4. Select that particle and use **Load selected node settings** to edit it again.
   The source data survives save/reload and undo/redo.

CPU Draw's **Use Sprite editor animation** checkbox temporarily disables the
animation without deleting it. While enabled and populated, Sprite editor data
takes precedence over the regular-grid Flipbook settings below. Its FPS/range/
loop settings come from the Sprite editor; Flipbook's lifetime-fit option does
not retime an authored Sprite editor sequence.

Part offsets use the source image dimensions as the particle's canvas; part
size and transform keys are applied to each particle's XY size. Hidden parts
do not draw. This adds geometry for the visible parts, not extra particles or
one scene object per particle. It does not add sorting between separate
transparent particles.

Bind the same-sized source texture in each engine. Unreal's CPU material also
needs the existing **Texture** and **AtlasRect** contract. This feature uses
CPU render metadata version **4**; use an SDK from the same release as the editor.

### Use a regular grid directly

Open **CPU Particle → Sprite Draw**, choose your texture, and enable **Flipbook**.
Set **Columns** and **Rows** to the sheet layout. For a 4×4 sheet at 12 frames
per second, enter 4, 4 and 12. Frames run left to right from the top row; the
first frame is 0. Turn off **Loop** to hold the last frame, or enable
**Fit animation to particle lifetime** to play the remaining cells once over
each particle's lifetime. In lifetime mode FPS and Loop are ignored. A paused
or slowed effect also pauses or slows its particle animation.

Columns and rows must each be 1–64, with at most 256 cells in total. FPS may be
0–1000; zero holds the start frame in FPS mode. These are Inspector fields:
no extra nodes or handwritten JSON are required. Blend mode and output
reduction also offer localized selection lists while retaining existing saved
string values.

Unity and Godot supply the atlas UV handling. In Unreal, the CPU particle
material must expose a vector **AtlasRect** with default `(0,0,1,1)` and sample
`Texture` at `TexCoord0 * AtlasRect.zw + AtlasRect.xy`. Existing particle color
and opacity setup stays the same. Unreal groups particles by frame, with at
most one instanced draw per occupied cell and emitter scope.

Flipbook uses render metadata `cpuParticleVersion:3`; Draw Matrix alone uses
version 2 and older CPU effects retain version 1. Use matching updated adapters
and native libraries. The existing 80-byte snapshot ABI is unchanged; animation
age and lifetime have a separate scoped native query.

## Limits, ownership and compatibility

* Root, ordinary Graph Group and Spawnable Group CPU systems are supported.
  Nested CPU/GPU containers inside particle stages, stage Draw nodes and deferred
  lifecycle nodes (`Delay`, `LifeTime`, etc.) fail compilation explicitly.
* Sprite is the renderer implemented here. Its orientation, position, size and
  colour come from its mandatory [Render Graph](render-graph.md), evaluated per
  view (Unreal Engine; not yet in Unity or Godot). Mesh Draw, Cone shape,
  collision, trails and particle-specific external targeted Signal delivery are
  not implemented. Incoming graph Signals are broadcast, not targeted by ID.
* A direct outer Signal connection preserves the input you wired, including
  named inputs such as Reset. The compiler inserts a relay in the exported
  program; you do not need to add one to the graph.
* Particle capacity and all queue capacities are fixed by the author. Full
  particle pools, excessive requested emission, memory limits or queue exhaustion
  fail visibly; updates before a failure are not transactionally rolled back.
  Restart the effect after correcting the resource/graph configuration.
* The whole-effect host owns contiguous work/default slabs and particle slots.
  CPU particle stepping does not allocate per particle/node/frame after creation.
  This is not a claim that unrelated existing Spawnable host paths never allocate.
* Time is monotonic. Seeking backwards requires recreating playback; no silent
  rewind/reset. Natural end stops emission and drains surviving particles;
  Stop/Force clears particles and queued CPU notifications.
* Root-only CPU effects use the existing `LFXP` envelope **format 4 / package 12**, adding a
  little-endian numeric CPU payload version 1. Template CPU systems or nested
  Spawnables use **format 5 / package 13**. Effects without CPU or nested
  Spawnables retain format 3 / package 11. Updated readers retain legacy reads;
  old readers reject new formats rather than silently discarding their contents.
* Render metadata adds `cpuParticleVersion: 1` and `cpuParticles`. Native snapshot
  ABI is 80 bytes; scoped event ABI is 88 bytes. Existing stable node IDs and
  existing value ABI are unchanged.

The standalone converter exports CPU systems without editor startup. The same compiler also exports GPU and Fluid2D effects. Focused authored regressions cover graph/package
contracts and native pools. Compiler-produced fixtures additionally exercise
native execution; these checks do not replace engine rendering acceptance.

Follow [Animate particle textures](sprite-animation.md) for the steps to cut cells, arrange frames and apply them.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).

### Experimental per-particle CPU Trail

On an enabled root CPU source choose **Use per-particle Trail**. Set **Maximum particles (1–64)**, **Points per particle (2–8)** and **Minimum movement (0.0001–10000)** in effect-local units. Each particle retains actual captured positions and their width and color; a live head follows even below the threshold. History is removed at the next capture after death and on stop/reset. Fade, death persistence and reverse seeking are unsupported. **Use sequential Chain** returns to birth-ordered links between living particles. An absent width curve does not implicitly subdivide. This CPU setting is limited to private UE PIE/cooked output (root, or the experimental Spawnable export above, where each instance keeps separate history) and separate unverified Unity/Godot manual offscreen diagnostics through [MCP](mcp-guide.md); normal export and general Scene support remain unavailable. GPU has a separate experimental Trail setting. Fixed capacity may reject settings even within the listed ranges. Rendering is unverified. Project format 22 and group format 13 are required for settings or history.

The fixed UE budget is 1,024 vertices and 3,072 indices without a profile; with a profile it is 10,240 vertices, 30,720 indices and 512 prepared points. Exceeding the budget stops the profile rather than displaying stale geometry.
