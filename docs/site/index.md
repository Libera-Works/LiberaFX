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

<div class="doc-card-grid">
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[1. Install and Start](getting-started.md)</span>
    <span class="doc-card-desc">Launch the editor, pick a theme, and connect a Live Preview or Live Game host.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[2. Learn the Workspace](workspace-tour.md)</span>
    <span class="doc-card-desc">Navigate the graph canvas, edit node inputs, wire pins, and inspect subgraphs.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[3. Make a Fountain](first-fountain.md)</span>
    <span class="doc-card-desc">Hands-on tutorial: tune emission, velocity, gravity, size, and lifetime in minutes.</span>
  </div>
</div>

## Create Effects (Artists & Designers)

<div class="doc-card-grid">
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[CPU Particles](cpu-particles.md)</span>
    <span class="doc-card-desc">Author Emission, Spawn, Update, Topology, and Draw graphs with full signal control.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[GPU Particles](gpu-particles.md)</span>
    <span class="doc-card-desc">Simulate up to 1,000,000+ particles on the GPU with Ease, Noise, Emitter shapes, and HLSL export.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Fluid2D](fluid-2d.md)</span>
    <span class="doc-card-desc">2D grid-based smoke, fire, free-surface water, and shallow-water simulations.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Particle Topology & Ribbons](particle-topology.md)</span>
    <span class="doc-card-desc">Build Chain, Trail, Spatial, Shortest Path, and Neighbor Propagation DAGs for ribbons.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Fields](fields.md) <span class="doc-badge doc-badge-dev">Now in Development</span></span>
    <span class="doc-card-desc">Reusable spatial force fields, attraction goals, and falloff masks across CPU, GPU, and Fluid2D.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Procedural Resources](procedural-resources.md)</span>
    <span class="doc-card-desc">Generate procedural meshes, textures, and materials directly inside the node graph.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Sprite Animation](sprite-animation.md)</span>
    <span class="doc-card-desc">Animate flipbooks, multi-part sprites, and F-Curve timelines for particles.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Graph Fundamentals](authoring.md)</span>
    <span class="doc-card-desc">Signals, Spawnables, Groups, and sequencing with the [Afterimage Gate](afterimage-gate.md) sample.</span>
  </div>
</div>

## Reference & Look Up

<div class="doc-card-grid">
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Windows & Panels](editor-reference.md)</span>
    <span class="doc-card-desc">Every editor panel, Inspector control, Outliner, Profiler, and shortcut.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Node Reference](node-reference.md)</span>
    <span class="doc-card-desc">Built-in math, vector, random, easing, and particle nodes with pin types.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Scalar Math & Easing](scalar-math-nodes.md)</span>
    <span class="doc-card-desc">Interpolation, remapping, and all 31 easing curves across CPU and GPU.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Glossary](glossary.md)</span>
    <span class="doc-card-desc">Definitions for LIBERA FX graph, topology, GPU, and runtime terms.</span>
  </div>
</div>

## For Programmers & Engine Integration

Technical documentation for integrating the native C++ runtime, Unreal/Unity/Godot SDKs, automated CLI pipelines, and MCP tools:

<div class="doc-card-grid">
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Connect & Deliver](production-workflow.md)</span>
    <span class="doc-card-desc">End-to-end pipeline from SDK setup and Live Preview to cooked runtime export.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[SDK & Runtime Reference](engine-integration.md)</span>
    <span class="doc-card-desc">Native ABI, coordinate systems, resource bindings, and engine-specific limits.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Batch Conversion](batch-conversion.md)</span>
    <span class="doc-card-desc">Headless CLI packaging and CI integration for game builds.</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[MCP Client Guide](mcp-guide.md)</span>
    <span class="doc-card-desc">Automate graph authoring, validation, and diagnostics over MCP.</span>
  </div>
</div>

## Help & Updates

- Nothing appears, or a connection fails? Open [Troubleshooting](troubleshooting.md).
- Looking for the latest downloads and changelogs? Check [Release Notes](release-notes.md).

[Preview downloads](https://github.com/Libra-Works/LibraFX/releases) ·
[Source repository](https://github.com/Libra-Works/LibraFX) ·
[MIT license](https://github.com/Libra-Works/LibraFX/blob/main/LICENSE)
