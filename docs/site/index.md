---
title: LIBERA FX Documentation
---

# LIBERA FX Manual

**[Download LIBERA FX {{ site.data.latest_release.version }}]({{ site.data.latest_release.url }})** (latest) · [What's new](release-notes.md) · [Install and start](getting-started.md)
{: .doc-download}

<div class="doc-film">
  <iframe src="https://www.youtube-nocookie.com/embed/2ZgtmED3XB4" title="LIBERA FX, written in particles" loading="lazy" referrerpolicy="strict-origin-when-cross-origin" allow="encrypted-media; picture-in-picture" allowfullscreen></iframe>
</div>

<div class="doc-hero" markdown="1">

**What is LIBERA FX?**  
LIBERA FX is a standalone authoring tool (DCC) for real-time VFX, independent of any game engine. You build effects as node graphs, not tied to one engine. To play what you make, the runtime ships with plugins for Unreal Engine, Unity and Godot as official **reference implementations**. Use them as they are, write your own plugin on the same runtime, or [bring it into another engine](custom-engine.md). An effect means the same in every engine and is drawn with that engine's own materials and lighting, and while you work you see it as it looks inside the engine.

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

## Coming from Another Tool

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Moving from Niagara](moving-from-niagara.md)
{: .doc-card-title}

Where each Niagara module and renderer lives in the Effect Graph, and what is still missing.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Moving from Unity VFX Graph](moving-from-vfx-graph.md)
{: .doc-card-title}

Contexts, blocks and outputs mapped to Emission, Spawn, Update and renderer cards.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Moving from Unity's Particle System](moving-from-shuriken.md)
{: .doc-card-title}

Each Shuriken module mapped to Effect Graph nodes, with reference effects to open.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Moving from Godot particles](moving-from-godot.md)
{: .doc-card-title}

GPUParticles3D, CPUParticles3D and ParticleProcessMaterial settings mapped to LIBERA FX.
{: .doc-card-desc}

</div>
</div>

## Create Effects (Artists & Designers)

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Graph Fundamentals](authoring.md)
{: .doc-card-title}

Signals, Spawnables, Groups, and sequencing with the [Fireworks](fireworks.md) sample.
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

[CPU Particles](cpu-particles.md)
{: .doc-card-title}

Build particle emitters and draw them as sprites, 3D models, metaballs, or ribbons.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[GPU Particles](gpu-particles.md)
{: .doc-card-title}

Simulate high-count particles on the GPU with shapes, noise, easing, and metaballs or models.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Point Sets](point-sets.md)
{: .doc-card-title}

Points from meshes, splines, curves or particles, to emit from and to feed Fields and Topologies.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Goals](particle-goals.md)
{: .doc-card-title}

Give each particle a target and a home, spring it back or make it arrive on time.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Constraints](constraints.md)
{: .doc-card-title}

Keep linked points together with the Constraint Solver; pin them and let links snap.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Topology](particle-topology.md)
{: .doc-card-title}

Join particles and points into trails, chains, webs and paths, and name the lines for ribbons, constraints and Fields.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Procedural Resources](procedural-resources.md)
{: .doc-card-title}

Generate procedural meshes, textures, and materials directly inside the node graph.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Draw a flame with nodes](flame-picture.md)
{: .doc-card-title}

Make a flame without a painted texture, and see step by step what Displace does.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[All kinds of noise](noises.md)
{: .doc-card-title}

See every kind of the Noise card with a picture, and what it is good for.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Make a fire breath and a lightning strike](breath-and-lightning.md)
{: .doc-card-title}

Many different flames from one baked picture, and one sprite that becomes a bolt of lightning.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[MCP Client Guide](mcp-guide.md)
{: .doc-card-title}

Let an AI client read these guides, edit graphs and check previews over MCP.
{: .doc-card-desc}

</div>
</div>

## Draw

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Draw](draw.md)
{: .doc-card-title}

Choose how an effect appears: sprites, models, metaballs, ribbons and decals, with their materials, targets and order.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Direct Draw](direct-draw.md)
{: .doc-card-title}

Place a single sprite, model, metaball, ribbon or decal without spawning particles.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Sprite Animation](sprite-animation.md)
{: .doc-card-title}

Cut an atlas into frames, layer parts and play them on each particle.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Ribbon](ribbon-renderer.md)
{: .doc-card-title}

Draw a strip along a line of points: trails, ropes, beams and sword arcs.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Decal](decal-renderer.md)
{: .doc-card-title}

Project decals onto the ground and walls, one per particle or one alone.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Vertex Animation](vertex-animation.md)
{: .doc-card-title}

Play a model that moves by itself from an animated .glb: a flag, a breaking box.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Light](light-renderer.md)
{: .doc-card-title}

Let particles light the ground and walls around them.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Render Graph](render-graph.md)
{: .doc-card-title}

Control per-particle position, facing, size, radius, and color for each camera view.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Render Target](render-targets.md)
{: .doc-card-title}

Draw into a screen buffer that a post-process reads, such as distortion.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Material Parameters](material-parameters.md)
{: .doc-card-title}

Pass values of each particle to your own engine materials by name.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Draw Order](draw-order.md)
{: .doc-card-title}

Decide which renderer draws first inside an effect, and sort whole groups against other effects.
{: .doc-card-desc}

</div>
</div>

## Fields and Fluids

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[World Fields](fields.md)
{: .doc-card-title}

Make effects react to each other with tagged velocity, density, noise, or curve fields.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Local Field](local-field.md)
{: .doc-card-title}

Fluids, flow maps and Fields that one effect makes and reads itself, scope by scope.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fluid](fluid.md)
{: .doc-card-title}

Smoke, ink, fire and water simulated on a 2D or 3D grid, carrying particles and other effects.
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

[Rotation & Random](quaternion-random.md)
{: .doc-card-title}

Quaternion rotation math and deterministic, seed-based random nodes.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[One after the other](one-by-one.md)
{: .doc-card-title}

Letters, lights and logos that do the same movement, each a little later.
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

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Connect & Deliver](production-workflow.md)
{: .doc-card-title}

End-to-end pipeline from SDK setup and Live Preview to cooked runtime export.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Game I/O](game-io.md)
{: .doc-card-title}

Send values and Signals between the game and an effect.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Game tags and time](game-tags.md)
{: .doc-card-title}

Hide, freeze, stop or find effects by the game's own tags; keep effects running while paused.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Effects in UI and 2D games](view-place.md)
{: .doc-card-title}

Show an effect on a button, a result screen or in a 2D level (Godot).
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Emit without new effects](emit-without-new-effects.md)
{: .doc-card-title}

Place an effect once and emit hits, shots and moves with Signals or points.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[SDK & Runtime Reference](engine-integration.md)
{: .doc-card-title}

Native ABI, coordinate systems, resource bindings, and runtime architecture.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Integrate into Your Own Engine](custom-engine.md)
{: .doc-card-title}

For engine programmers: put Core into an in-house engine — build, frame loop, drawing, shaders, GPU, engine data.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Libera Shader Language (.lsl)](shader-language.md)
{: .doc-card-title}

Portable .lsl intermediate shader syntax, .shader.json schema, LIBERA_* macros, validation rules, and backends.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Quality & Platform Limits](scalability.md)
{: .doc-card-title}

Scale effects per quality tier and set per-platform limits with profiles.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Limits & Costs](limits-and-costs.md)
{: .doc-card-title}

Default runtime budgets, limit IDs, profile overrides, and measured cost counters.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Engine Differences](engine-differences.md)
{: .doc-card-title}

Feature parity table and known limits across Unreal Engine, Unity, and Godot.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Time and Determinism](time-and-determinism.md)
{: .doc-card-title}

What repeats bit for bit, what does not, and how time reaches an effect.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Large Worlds and Long Play](large-worlds.md)
{: .doc-card-title}

Effects far from the world origin and after hours of play: the effect origin, World Position and exact time.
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

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Troubleshooting](troubleshooting.md)
{: .doc-card-title}

Nothing appears, or a connection fails.
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Release Notes](release-notes.md)
{: .doc-card-title}

The latest downloads and what changed in each release.
{: .doc-card-desc}

</div>
</div>

[Preview downloads](https://github.com/Libera-Works/LiberaFX/releases) ·
[Source repository](https://github.com/Libera-Works/LiberaFX) ·
[MIT license](https://github.com/Libera-Works/LiberaFX/blob/main/LICENSE)
