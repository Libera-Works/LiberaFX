---
title: LIBERA FX Documentation
---

# LIBERA FX Manual

<div class="doc-hero" markdown="1">

**What is LIBERA FX?**  
LIBERA FX is an engine-agnostic, node-based VFX authoring tool for **Unity, Unreal Engine, and Godot**. Build particle systems, fluids, procedural meshes/materials, and multi-pass ribbon topologies in one visual graph editor, preview them live in your engine, and export deterministic runtime packages.

[![LIBERA FX editor workspace showing node graph, Inspector, Outliner, and playback controls](images/editor/workspace.png)](images/editor/workspace.png)

[![Freshly captured SolarSystem sample graph in LIBERA FX](images/editor/workspace-graph.png)](images/editor/workspace-graph.png)

</div>

## Getting Started

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[1. Install and Start](getting-started.md)
{: .doc-card-title}

Launch the editor, pick a theme, and connect a Live Preview or Live Game host.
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

## Create Effects (Artists & Designers)

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[CPU Particles](cpu-particles.md)
{: .doc-card-title}

Author Emission, Spawn, Update, Topology, and Draw graphs with full signal control.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[GPU Particles](gpu-particles.md)
{: .doc-card-title}

Simulate up to 1,000,000+ particles on the GPU with Ease, Noise, Emitter shapes, and HLSL export.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fluid2D](fluid-2d.md)
{: .doc-card-title}

2D grid-based smoke, fire, free-surface water, and shallow-water simulations.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Local Field](local-field.md)
{: .doc-card-title}

Fluids and flow-map textures that an effect makes and its own GPU particles read, scope by scope.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fluid3D](fluid-3d.md)
{: .doc-card-title}

Volumetric smoke, fire and grid water connected to Fields (Unreal).
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Particle Topology & Ribbons](particle-topology.md)
{: .doc-card-title}

Build Chain, Trail, Spatial, Shortest Path, and Neighbor Propagation DAGs for ribbons.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fields](fields.md) <span class="doc-badge doc-badge-dev">Now in Development</span>
{: .doc-card-title}

Reusable spatial force fields, attraction goals, and falloff masks across CPU, GPU, and Fluid2D.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Procedural Resources](procedural-resources.md)
{: .doc-card-title}

Generate procedural meshes, textures, and materials directly inside the node graph.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Sprite Animation](sprite-animation.md)
{: .doc-card-title}

Animate flipbooks, multi-part sprites, and F-Curve timelines for particles.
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

Automate graph authoring, validation, and diagnostics over MCP.
{: .doc-card-desc}

</div>
</div>

## Help & Updates

- Nothing appears, or a connection fails? Open [Troubleshooting](troubleshooting.md).
- Looking for the latest downloads and changelogs? Check [Release Notes](release-notes.md).

[Preview downloads](https://github.com/Libera-Works/LiberaFX/releases) ·
[Source repository](https://github.com/Libera-Works/LiberaFX) ·
[MIT license](https://github.com/Libera-Works/LiberaFX/blob/main/LICENSE)
