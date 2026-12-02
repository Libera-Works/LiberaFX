---
title: GPU Particle Authoring
---

[Home](index.md) · [Editor reference](editor-reference.md) · [Built-in nodes](node-reference.md)

# GPU Particle Authoring

Use **GPU Particle** for large particle fields. Set initial values in **Spawn**, motion in **Update**, and appearance in **RenderBillboard**. Double-click the container to open its workspace.

General Trail and Chain output is not supported. The private Unreal CPU and GPU profiles are experimental and rendering is unverified.
Private development-only CPU and GPU experiments use different execution policies and are not interchangeable. They do not enable normal Ribbon authoring, effect export, or playback.
For an unverified experimental GPU Ribbon, select a root GPU Particle and use **Enable experimental GPU sequential Ribbon** in the Inspector. Set capacity to at most 256 and explicitly set Spawn Rate first; the unchanged default white billboard and emitter shape are replaced, and Undo restores the prior state. Only the single-root Spawn → Update profile is accepted. Choose Chain or Trail, Single or Cross, and optionally width curve and wave. For a UE PIE color test the root graph must contain the GPU particle alone. Connect one resource-identity capable Unreal editor; no material binding is required. Save the project, keep the particle selected and choose **Create Unreal color test…** in the Inspector (also available from File), using a new local filename. Material, textures and lighting are not shown, normal export remains blocked, and engine rendering is unverified.

Keep the `.lfxp` and same-name `.lfxribbon.json` together. In Unreal choose **Tools → LIBERA FX diagnostics → Import GPU PIE vertex-color diagnostic...**, select the `.lfxp` (not the project or companion) and explicitly accept the diagnostic restrictions. The companion is read automatically. If saving fails, retry with another new name and check for a conflicting payload, companion or `.ribbon-*.partial`; do not delete others' files.

Use **Use Cross Ribbon** or **Use Single Ribbon** to change the saved mode as one undoable edit. Cross adds a perpendicular strip with the same center, width, color and UV. This UE-only GPU profile uses world space and permits capacity up to 256; without a width profile Cross can produce up to 3,060 vertices for 255 edges. Capacity and other limits still fail closed. Performance and Unity/Godot equivalence are unverified. Cross diagnostics and cooked material exports use distinct package versions and are never silently converted to Single.

For per-particle history, set GPU capacity to 1–64, then select **Use per-particle GPU Trail**. **Particle capacity / Trail maximum (1–64)** equals GPU capacity, unlike CPU's independent live-particle limit. Set **Points per particle (2–8)** and **Minimum movement (0.0001–10000)** in effect-local units. Actual captured positions, width and color are retained per particle; the live head follows even below the threshold. Dead particles lose history; a reused slot starts a new ID with no inherited trail. **Use sequential GPU Chain** explicitly returns to links between living particles; change capacity only after that switch. Profile and wave edits preserve Trail. Without an explicit profile, edges are not subdivided.

This private root UE 5.8 DX12 single-GPU path is unverified. Both the PIE color diagnostic and cooked material path require an identity actor transform: position exactly zero, identity rotation and unit scale. Non-origin placement is rejected pending a precision-safe solution. Child scopes, seeking, fade, persistence after death, normal export, Unity and Godot are unsupported. GPU uses float and CPU uses double, so numeric equivalence is unverified. Cross plus profile can allocate up to about 4.15 MB per retained generation even for few live particles; performance is unmeasured. Diagnostic v14 and cooked v15 use separate policy and purposes. Graph/history require project format 23; group assets require format 14. Writer/native roundtrip and visible playback remain unverified.

The Inspector's **GPU width along each path** edits 1–32 distance keys and a particle width scale of 0–10,000. Distance is normalized from 0 to 1 separately on each live path; the width is particle size X × scale × max(0, curve). Keys have values 0–1,000,000 and Constant, Linear or Cubic interpolation; slopes and weights can be edited with MCP. **Enable width wave** optionally multiplies width by max(0, 1 + amplitude × sin(2π × (cycles per path × distance − cycles per second × scope time + initial phase))). Amplitude is 0–1, cycles per path 0–2, speed −10–10 and phase 0–1 cycles; positive speed travels from start to end. Zero width is allowed. Wave does not change center, color or UV. Scope time is the recorded GPU frame time, not a GPU completion acknowledgment; seeking is unsupported, and pause behavior, float precision and visible output are unverified. Nonzero values that underflow float or convert to subnormal float and distances that collide after float conversion are rejected. Fixed sampling uses at least one segment per edge and at most 1/16 normalized distance per step; it cannot guarantee capturing sharp features or exact keys. At capacity 256 Cross can use up to 48,960 vertices. Removing the profile and wave restores the legacy width behavior; Trail remains Trail until explicitly switched to Chain. Only the root UE private profiles are supported, not normal export, Unity or Godot. Projects with this state in graph or history use at least format 20; group assets use at least format 11.

In Unreal, use **Tools → LIBERA FX diagnostics → Import GPU PIE vertex-color diagnostic...**, assign the diagnostic asset to a GPU Ribbon component, enable its limited preview and explicitly accept its restricted-host conditions. In PIE, select the component and use its Details controls to play, stop or reimport. Reimport revokes playback first; failure preserves the previous bytes and path without resuming. This requires UE 5.8, DX12, one GPU and a visible identity-transform actor; it is not material, texture, lighting or standard transparency-sorting support.

The separate **Experimental CPU / GPU Ribbon material export (unverified)…** command requires a root graph containing only the GPU Particle and an Engine Material connected to its Material input, with a registered real Unreal `material:0` binding on the Engine Material and one connected identity-capable Unreal editor. It writes a distinct GPU `.lfxp` and companion (Chain v9/v11/v13, Trail v15); it does not overwrite or enable normal export. Independent trusted-artifact, project, material and restricted-host approval is required in Unreal; the companion hash or export does not provide approval or compiler provenance. Editor/PIE actual material playback is rejected. Cooked playback and its UI remain unverified.

The unverified Unreal source path uses **Tools → LIBERA FX experimental cooked GPU → Import cooked GPU Ribbon actual-material candidate...**. In the imported asset's Details, an owner uses **Register independently trusted cooked pair + material...** to select a separately trusted cooked pair and exact base UMaterial and confirm the stated restrictions. Byte equality is not provenance. **Assign to selected actor's existing Libra Effect...** assigns the asset to its existing GpuEffect slot as one undoable edit; no extra particle component is required. The actor must stay at the origin with identity rotation and unit scale; native coordinates use `EffectAxes=(1,2,3)` and `HostUnitsPerMetre=1`. Non-origin placement is rejected pending precision-safe support, not silently applied to existing World particles or Trail history. Standard transparent sorting is unsupported. Reimport revokes approval first; failure preserves the previous bytes and path without resuming. UE 5.8 DX12 single-GPU cooked playback, shader behavior, visible results and performance have not been verified.

Identity placement does not guarantee float precision for large authored positions or arbitrarily small widths and velocities. Particles emitted from an origin actor can themselves travel far away and lose precision; this remains unresolved. For example, at World X = 2,097,152, the float spacing (ULP) is 0.25: movement of 1/60 or width 0.1 can be lost. Particle positions, Trail samples and vertices use absolute World floats; later view translation cannot restore lost precision. The origin-only check does not detect or guarantee against large coordinates or sub-ULP arithmetic generated by the graph.
Legacy version-1 Trail/Chain drafts can be created or changed only through MCP; the private GPU Trail above is separate. A draft on either particle type blocks whole-effect compilation and package export; a GPU particle draft also blocks that particle's GPU source export. To remove one, select the particle in its containing graph and choose **Remove Trail / Chain draft** in the Inspector (or in GPU Flow). This removal can be undone; unlock the workspace, node and parameter if the button is disabled. MCP can also remove it with `libera_graph_set_particle_topology`, the particle's `nodeId` and `draft: null`. See the [MCP guide](mcp-guide.md).

When package export is blocked, the status names the first affected particle and any containing groups. Open the groups in that order to find it; retry export after removal to check for other drafts.

The outer graph controls effect timing and Signals; GPU kernels calculate particle values. For grid-based smoke, water or fire, use [Fluid2D](fluid-2d.md) in the same workspace. See [GPU terms](glossary.md#gpu) when you need a definition.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Try the bundled samples

These are editable starting points, not templates requiring an imported image.
Use a LIBERA FX build containing the samples and a matching engine integration
that supports GPU particles and Fluid2D. Connect the engine preview as described
in the [production workflow](production-workflow.md); compiling alone does not
show the result. The expected appearances below are design intentions, not
screenshots or verified engine results.

| Sample in `Assets/Samples` | What it demonstrates |
| --- | --- |
| `GpuCurlTurbulence.lfxproj` | A small blue particle cloud following Curl Noise, with Turbulence changing its speed. Start here. |
| `GpuFluidVelocity.lfxproj` | Particles sampling a Fluid2D smoke solver's velocity output. |
| `GpuCurl100k.lfxproj` | The larger Curl Noise example: capacity 100,000 and 12,500 particles per second. Increase load only after checking your target GPU. |

### Curl and turbulence: follow a moving field

This sample creates a blue cloud drifting along swirling paths. **Curl Noise**
provides the direction, and **Turbulence** varies the speed across space and
time. It does not use a fluid simulation.

1. Use **File → Open** to open `Assets/Samples/GpuCurlTurbulence.lfxproj`,
   then **Save As** to save a working copy. Double-click `GpuCurlTurbulence`.
2. The flow has **Spawn**, **Update** and **RenderBillboard** for the initial
   settings, motion while alive, and appearance. **Particle capacity** is `4096`
   and **Particles per second** is `240`. Blue particles start inside a sphere
   of radius `1.5`. RenderBillboard uses the built-in white image `builtin:white`.
3. Connect the preview, set FPS to `60` and the range to `0–1200`, then play.
   The intended result is a gradually filling, drifting blue cloud. Capacity is
   a limit, not the number of immediately visible particles; allow time for
   emission and the one-second fade-in.
4. Open **Spawn → Open kernel** and select **Kernel Graph**. Find the
   `Constant : Float` written to `Lifetime` in **Attribute writes** and select
   it. Under **GPU properties**, change **Constant components** from `12` to
   `6` and press **Apply properties**. Lifetime is set when a particle is born,
   so restart from the beginning to compare. Similarly, select the
   `Constant : Float2` written to `Size` and change `0.025, 0.025` to
   `0.05, 0.05` to make newly spawned particles larger.
5. Return with **Flow**, then choose **Update → Open kernel**. If the graph is
   crowded, use **Frame all** and pan or zoom. Follow the output of
   `Curl Noise : Float3` to input A of `Mul : Float3`. Select the
   `Constant : Float` connected to that Mul's B, change **Constant components**
   from `1.2` to `0.5`, and press **Apply properties**. The swirling motion
   should become gentler. A separate upward movement is still added, so
   particles will not stop.
6. In the same Update graph, find the `Mul : Float` connected to the output of
   `Turbulence : Float`. Select the `Constant : Float` connected to that Mul's
   A and change `0.65` to `0`, then **Apply properties**. This reduces the
   speed variation from turbulence, and also lowers the overall speed multiplier.
   Use **Compile** to check diagnostics, then restart preview and compare with
   the original values.

The value of a `Constant` appears on the right when selected. Several nodes
share the same name, so use the connections and types above to identify them.

<span id="gpu-fluid-velocity"></span>

### Fluid2D velocity: carry particles with the solver

1. Open `Assets/Samples/GpuFluidVelocity.lfxproj` and save a separate copy.
   The main graph contains `Fluid2D velocity source` and `Particles following
   fluid` in the same scope. No graph wire is needed: the generated resource
   binding is stored on the particle container.
2. Open `Particles following fluid`. In its flow settings, `fluidVelocity` is a
   FlowMap bound to the fluid node's `VelocityOutput`, using raw velocity and
   generated-plane coordinates. The fluid solver runs before the consumer.
   To rebind it, use **Generated output in this scope**, select the fluid node
   and `VelocityOutput`, then **Use generated output**.
3. Open **Update → Open kernel** and inspect the **Kernel Graph**.
   `Read Attribute · Position` connects to `Flow Map · fluidVelocity`, which
   reads the fluid velocity at the particle's position. Its output is written
   to `Velocity` and also multiplied by `Read Uniform · Delta Time (deltaTime)`
   to advance Position. Spawn places particles near the smoke source, with
   capacity `2048`, `100` per second and a `4`-second lifetime.
4. Connect a compatible engine, set preview to `60` FPS and `0–600`, and play.
   The intended result is yellow particles carried by the smoke velocity.
   The 64 × 64 fluid's output plane is off so the particles are easier to
   see; simulation still runs. Turn **Output plane: Auto / On / Off** on in
   the fluid workspace to compare with the smoke.

To make the particles follow the flow more slowly, change the Update graph.
Drag from an output pin to an input pin to connect nodes.

1. Press `Space` or right-click inside the kernel canvas to add a `Mul` node (`Vector3`). Select the `Constant : Vector3` connected to the new Mul's B and edit its `X / Y / Z` components in the **Inspector** panel (`0.5, 0.5, 0.5`).
2. Connect the output of `Flow Map · fluidVelocity` to input A of the new `Mul : Vector3`. This replaces the existing connection to A.
3. Connect the new Mul's output to input A of the existing `Mul : Vector3` that multiplies by time (its B is wired from **Stage Input** → `DeltaTime`).
4. Wire the new Mul's output directly to **Stage Output** → `Velocity`. The same multiplier now applies to both the velocity output and the calculation that advances Position.
5. Use **Compile** to check diagnostics, restart preview and compare. The yellow particles should follow the fluid more slowly than before.

Outside the producer domain, sampling clamps to its edge. Both transforms
must be invertible; moving the producer and consumer apart changes the sampled
region. Parent/child resource sharing and same-frame cycles are unsupported.
For density sampling and other output details, see
[Fluid2D: Drive another GPU particle system](fluid-2d.md#drive-another-gpu-particle-system).

## Open the particle program

1. In **Node List → Core / GPU**, add **GPU Particle** to the main graph.
2. Double-click **GPU Particle**. The
   breadcrumb changes from the CPU graph to the GPU workspace.
3. Use **Open kernel** on a Spawn or Update card to edit its calculations.
   **Flow** returns to the flow; **Main graph** returns to the main graph.

![GPU Particle workspace showing the Spawn flow card, GPU palette, and renderer properties](images/editor/gpu-flow.png)

This image shows an earlier UI and starter program, not the samples above.
Its status message does not describe the current engine integrations.

The center lists the authored execution order, **not** a trace of a running
effect. Read the cards in this order:

| Phase | What to edit |
| --- | --- |
| **Spawn** | Initial particle attributes, such as Position, Velocity, Lifetime, Size, and Color. In the starter program, `emitterPosition` is the emission position supplied by the effect. |
| **Update** | Motion while particles are alive. Read the current position or velocity, calculate the next values, and write them back to the attributes. Multiply a rate per second by the elapsed time, `deltaTime`. |
| **RenderBillboard** | Drawing of the simulated state. Set the texture, material preset, and draw-size multiplier in the renderer properties. A draw-size multiplier changes the rendered size, not the simulated Size attribute. |

### Choose the initial Spawn shape

The **Spawn position shape** selector is on the Spawn flow card. It controls
where each new particle is initially placed; it does not change billboard draw
geometry. Choose **Point**, **Box (volume)**, **Sphere (uniform volume)**, or
**Circle (XY circumference)**. Box uses non-negative half-extents; Sphere and
Circle use a non-negative radius. Sphere distributes particles uniformly inside
its volume; Circle places them on its XY circumference and keeps Z unchanged.

The shape adds a seeded, per-particle offset to the value written to Spawn's
**Position** attribute. If Spawn has no Position write, the offset is centered
on the host-provided `emitterPosition`. Point adds no offset. Existing GPU
documents without a saved shape keep their previous Spawn position behavior
and are shown as Point when opened.
After editing Box half-extents or a Sphere/Circle radius, use **Apply shape
dimensions** on the Spawn card to save the values.

Set **Particle capacity** at program level and apply the change with the
checkmark. Capacity limits the particle storage; it is not an emission rate.

## Use Sprite editor animation and layered parts

Open **Window → Sprite Animation** and author the cells, frame order, individual
durations or layered composition. Select **GPU Particle** in the same graph and
choose **Apply to selected node**. **Load selected node settings** reopens the
authored data. No animation kernel needs to be built by hand.

The updated billboard renderer samples that timeline on the GPU using each
particle's age. Visible parts retain their position/rotation/scale keys and
order inside each particle. The parts share its simulation state; they do not
create more simulated particles or require particle readback. More parts still
mean more vertices and overdraw. Transparent particles are not globally sorted.

In the GPU renderer settings, **Use Sprite editor animation** toggles the
authored data without deleting it; apply the renderer settings to save the change.
The editor's range, loop and FPS settings control playback, and effect time
scaling controls particle age. The source texture binding must match the
authored image dimensions. Frame/key times that collapse at GPU float precision
are rejected explicitly.

This requires GPU executable payload **4**, renderer bindings **2**, and matching
updated native adapters and billboard shaders. The particle buffer layout and
compute-kernel format are unchanged. Older Preview binaries are not updated by
publishing this documentation. See [CPU Sprite animation](cpu-particles.md)
for the authoring workflow and the distinction from a regular-grid Flipbook.

Unity separates GPU simulation updates from camera submission, retaining the last
visible state while time is held. Ordinary camera rendering, Stop and replay were
checked in Windows / Unity 7000.0.0a16 / D3D11 Play Mode. Unity 7 alpha needs
`-enable-builtin-rp-fallback` when testing the bundled shaders.

## Edit a kernel

![Spawn kernel graph with a typed operation palette, value nodes, and attribute writes](images/editor/gpu-kernel.png)

This earlier UI image illustrates the graph layout, not the current sample.

1. Open a Spawn kernel and select the `Constant` driving **Stage Output** → **Lifetime**.
   For a first experiment, change its value in the **Inspector** panel, then compile. This
   changes particle lifetime, not the lifetime of the enclosing CPU effect.
2. To add a calculation, press `Space` (or right-click) on the canvas, search for the operation,
   and connect its output to a compatible input. Select a node to inspect and edit its
   settings (including `X / Y / Z / W` vector components, result type, and custom attributes) in the main **Inspector** panel.
3. Drag from **Stage Input** pins (`Position`, `Velocity`, `Age`, `DeltaTime`, custom attributes, etc.) into math nodes, and wire results into **Stage Output** pins (`Position`, `Velocity`, `Color`, `Size`, `Rotation`, `Age`, `Lifetime`, or custom attributes).
   When no node is selected, the **Inspector** shows stage settings: **Customize Age Update**, unlimited typed **Custom Attributes** (backed by an extended buffer when beyond the built-in slots), **Particles per second**, **Initial burst**, and **Warmup time (s)**.
   Check **Diagnostics** for mismatched types, missing inputs, or invalid flow.

Drag from an output pin to an input pin to connect nodes. Connecting a new
wire to an input replaces its previous connection. Adding a node alone does not
change the particles: check that its result reaches another calculation or an
**Attribute write**.

<details markdown="1">
<summary>About the text view</summary>

**Typed DSL** displays and edits the same content as **Kernel Graph** in text.
It is not needed to author with nodes. It is a restricted language, not HLSL or
a general scripting console. **Graph → text** generates the text;
**Apply text → IR** applies changes. Invalid text remains a draft without
replacing the last valid graph.
</details>

## Compile, export, and verify in the engine

Run **Compile** and fix diagnostics before exporting. The workspace can export
portable IR or supported shader source; retain the matching metadata when
exporting a shader. **A successful compile or export does not run the GPU.**
Use the target engine's integration to resolve bindings, build or import the
backend artifacts, and verify simulated motion and rendering. Do not treat
standalone shader source or internal instruction data as a complete GPU effect; export and load the full `.lfxp` package.
The editor exports GPU effects in the same `.lfxp` package as CPU effects;
the standalone converter uses the same compiler for CPU, GPU and Fluid2D effects. Use an engine SDK from the same release. See [Engine integration](engine-integration.md).

Follow [Animate particle textures](sprite-animation.md) for the steps to cut cells, arrange frames and apply them.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
