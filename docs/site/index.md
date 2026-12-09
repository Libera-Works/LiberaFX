---
title: LIBERA FX Documentation
---

# LIBERA FX Manual

<div class="doc-hero" markdown="1">

**What is LIBERA FX?**  
LIBERA FX is an engine-agnostic, node-based VFX authoring tool for **Unity, Unreal Engine, and Godot**. Build CPU and GPU particles, 2D and 3D fluids, procedural meshes and materials, Point Sets, World Fields and ribbon topologies in one visual graph editor, preview them live in your engine, and export runtime packages that the engine plays.

[![LIBERA FX editor workspace showing node graph, Inspector, Outliner, and playback controls](images/editor/workspace-en.png)](images/editor/workspace-en.png)

[![The CpuFountain sample Effect Graph in LIBERA FX](images/editor/workspace-graph-en.png)](images/editor/workspace-graph-en.png)

</div>

## Getting Started

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[1. Install and Start](getting-started.md)
{: .doc-card-title}

Install the editor, open a sample from its root cards, and choose how to preview it in your engine.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[2. Learn the Workspace](workspace-tour.md)
{: .doc-card-title}

Navigate the graph canvas, edit node inputs, wire pins, and inspect subgraphs.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[3. Make a Fountain](first-fountain.md)
{: .doc-card-title}

Hands-on tutorial: tune emission, velocity, gravity, size, and lifetime in minutes.
{: .doc-card-desc}

</div>
</div>

## Point Sets: emit from any shape

A **Point Set** turns a shape into named points that every graph can use: particles are born on its surface, World Fields collect it, and Topologies join it into lines. Build one in the **Attribute Graph** from a **Procedural Model**, an engine **static** or **skinned mesh** (bones, bone groups and morphs included), the live particles of a CPU system (**Particle Points**) or the lines of a topology (**Topology Points**), and name it with a **Point Set Output**. Each point carries Position, Normal, Tangent, UV0, UV1 and Color, and a mesh keeps its triangles so particles spread evenly by area or by a painted **weight**.

[![Point Set routes: the Attribute Graph feeds Emission, a World Field and a Topology](images/editor/point-set-route-topology-en.png)](images/editor/point-set-route-topology-en.png)

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Emit from a shape in five minutes](point-sets.md)
{: .doc-card-title}

Open the CpuMeshSurface sample, look at the points in the Point Set viewer, and spawn particles on a sphere that fly out along its normals.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Four routes](point-sets.md#what-a-point-set-is)
{: .doc-card-title}

Attribute → Emission, → Field, → Topology, and Field → Topology: the same points drive spawning, forces and ribbons. Samples CpuPointSetField, CpuPointSetTopology and CpuPointSetFieldTopology.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Engine and skeletal meshes](point-sets.md#use-engine-meshes)
{: .doc-card-title}

Sample a game mesh, or a character's skinned mesh as it animates: pick bones or bone groups, follow morphs, and weight the surface.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Curves and splines](point-sets.md#use-a-curve)
{: .doc-card-title}

Emit along a curve like a fuse, ride and circle it, draw it as a ribbon, or blow wind along it. Edit the curve in the editor or take splines from Unreal, Unity and Godot. Samples CpuCurveSweep, CpuCurveRibbon and CpuCurveOrbit.
{: .doc-card-desc}

</div>
</div>

## World Field kinds: combine, formulas, lines and moving air

The World Field graph now builds Fields of its own, read by the effect that has them with the same **World Field** outputs (Influence, Force, Direction…). **Composite Field** adds, masks, blends or picks between Fields; **Procedural Field** is curl noise, a gradient or a radial push with no edge; **Derived Field** clings to the effect's own particle ribbons or topology lines; **Simulation Field** is air that moves by itself, so a push rolls up into swirls and vortex rings. CPU and GPU particles read them in Unity, Unreal Engine and Godot.

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Field kinds](fields.md#field-kinds-combine-formulas-lines-and-moving-air)
{: .doc-card-title}

What each kind does, how to chain Composites, and the limits of the Simulation grid.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Samples to start from](fields.md#field-kinds-combine-formulas-lines-and-moving-air)
{: .doc-card-title}

FieldNoiseSphere (turbulence inside a ball), FieldVortexPuff (a puff of air that becomes a vortex ring), FieldWebLines (particles that cling to lines) and FieldFluidCarry (smoke that carries another system's dust).
{: .doc-card-desc}

</div>
</div>

## Create Effects (Artists & Designers)

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[CPU Particles](cpu-particles.md)
{: .doc-card-title}

Author Emission, Spawn, Update and Topology graphs, and draw particles with sprite, model and ribbon renderers.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[GPU Particles](gpu-particles.md)
{: .doc-card-title}

Simulate large particle counts on the GPU with typed kernels, Noise, Ease and emitter shapes.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Sprite Animation](sprite-animation.md)
{: .doc-card-title}

Cut an atlas into frames, layer parts and play them on each particle.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Signals and lifecycle](signals-and-lifecycle.md)
{: .doc-card-title}

Start, sequence and end work with Signals, timeline keys and phases.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Graph and Spawnable Groups](groups.md)
{: .doc-card-title}

Reuse parts of a graph and spawn independent instances such as bursts.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Direct Draw](direct-draw.md)
{: .doc-card-title}

Draw one sprite, model or ribbon without a particle system.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Game I/O](game-io.md)
{: .doc-card-title}

Send values and Signals between the game and an effect.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Point Sets](point-sets.md)
{: .doc-card-title}

Emit particles from the points of a procedural, engine or skeletal mesh, or of another particle system.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Ribbons & Trails](ribbon-draw.md)
{: .doc-card-title}

Draw ropes, beams, sword arcs and trails with Ribbon Draw.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Particle Topology & Ribbons](particle-topology.md)
{: .doc-card-title}

Join particles into trails, chains, webs and paths, and draw them as ribbons.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Render Graph](render-graph.md)
{: .doc-card-title}

Decide position, facing, size and color per particle and per view for every renderer.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fluid2D](fluid-2d.md)
{: .doc-card-title}

2D grid-based smoke, fire, free-surface water, and shallow-water simulations.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fluid3D](fluid-3d.md)
{: .doc-card-title}

Volumetric smoke, fire and grid water connected to Fields.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Local Field](local-field.md)
{: .doc-card-title}

Fluids and flow-map textures that an effect makes and its own GPU particles read, scope by scope.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[World Fields](fields.md)
{: .doc-card-title}

Let effects react to each other through tags: glow near another effect, pull toward it, or capture its particles.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Procedural Resources](procedural-resources.md)
{: .doc-card-title}

Generate procedural meshes, textures, and materials directly inside the node graph.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Graph Fundamentals](authoring.md)
{: .doc-card-title}

Signals, Spawnables, Groups, and sequencing with the [Afterimage Gate](afterimage-gate.md) sample.
{: .doc-card-desc}

</div>
</div>

## Reference & Look Up

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Windows & Panels](editor-reference.md)
{: .doc-card-title}

Every editor panel, Inspector control, Outliner, Profiler, and shortcut.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Node Reference](node-reference.md)
{: .doc-card-title}

Built-in math, vector, random, easing, and particle nodes with pin types.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Scalar Math & Easing](scalar-math-nodes.md)
{: .doc-card-title}

Interpolation, remapping, and all 31 easing curves across CPU and GPU.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Glossary](glossary.md)
{: .doc-card-title}

Definitions for LIBERA FX graph, topology, GPU, and runtime terms.
{: .doc-card-desc}

</div>
</div>

## For Programmers & Engine Integration

Technical documentation for integrating the native C++ runtime, Unreal/Unity/Godot SDKs, automated CLI pipelines, and MCP tools:

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Connect & Deliver](production-workflow.md)
{: .doc-card-title}

End-to-end pipeline from SDK setup and Live Preview to cooked runtime export.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[SDK & Runtime Reference](engine-integration.md)
{: .doc-card-title}

Native ABI, coordinate systems, resource bindings, and engine-specific limits.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Batch Conversion](batch-conversion.md)
{: .doc-card-title}

Headless CLI packaging and CI integration for game builds.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[MCP Client Guide](mcp-guide.md)
{: .doc-card-title}

Let an AI client read these guides, edit graphs and check previews over MCP.
{: .doc-card-desc}

</div>
</div>

## Help & Updates

- Nothing appears, or a connection fails? Open [Troubleshooting](troubleshooting.md).
- Looking for the latest downloads and changelogs? Check [Release Notes](release-notes.md).

[Preview downloads](https://github.com/Libera-Works/LiberaFX/releases) ·
[Source repository](https://github.com/Libera-Works/LiberaFX) ·
[MIT license](https://github.com/Libera-Works/LiberaFX/blob/main/LICENSE)
