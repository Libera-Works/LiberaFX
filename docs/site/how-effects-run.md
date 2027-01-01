---
title: How an effect runs
---

[Documentation home](index.md) · [SDK and runtime reference](engine-integration.md) · [Integrate into your own engine](custom-engine.md)

# How an effect runs

> **Audience:** programmers and technical artists who want to know what happens between a node on the screen and a particle in the game.

LIBERA FX is a standalone authoring tool that belongs to no engine. You build an effect once and export it for each target engine. The packages have the same form; only the references to the assets of the engine differ. The same shared runtime plays them everywhere. The plugins for Unreal Engine, Unity and Godot are reference implementations of that runtime plugin.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## From graph to screen {#pipeline}

An effect follows one fixed path from the editor to the game. Knowing each step helps you debug issues, keep version control clean and integrate LIBERA FX into your own engine.

```text
+----------------+     +------------------+
|  Editor graph  | <-> |  .lfxproj (text) |
+----------------+     +------------------+
                                |
                                v
                       +------------------+
                       |    Converter     |
                       +------------------+
                                |
                                v
                       +------------------+
                       | .lfxp (package)  |
                       +------------------+
                                |
                                v
                       +------------------+
                       |   Core in game   |
                       +------------------+
                                |
                                v
                       +------------------+
                       |  Engine plugin   |
                       +------------------+
```

The editor edits a text project file (`.lfxproj`). The converter compiles that project into a binary package (`.lfxp`). In the game, **Core** loads and runs the package, and the engine plugin turns Core's output into draw calls.

## The effect itself: LIBERA FX Carina {#carina}

Changing one node produces a small diff in Git, and a broken line does not stop you from opening the rest of a graph. Both come from how an effect is stored.

The language of an effect is called **LIBERA FX Carina**. Carina means the keel of a ship. Every LIBERA FX effect stands on it.

Carina is the effect: the form that you make and the file keeps. The node graph and the text are two views of it. Each node is one call on its own line, and the name of the line is the name of the node. A `.lfxproj` file is JSON. Inside it, each graph holds `"code"` (a list of Carina lines) and `"layout"` (where cards sit on screen). Only `"code"`, curves, references and settings affect the result; `"layout"` is look only. Moving cards around never changes behaviour.

Here is a shortened example from the bundled sample `CpuFountain`, in stage `Spawn`:

```text
spread = multiplyVector3(deterministicRandomDirection, (1.6, 0.8, 1.6))
upwardVelocity = addVector3(spread, (0, 7.4, 0))
on spawn {
  particle.write(position: emitterPosition, velocity: upwardVelocity, life: particleLifetime)
}
```

Outside `on`, line order has no meaning: those lines define values. Inside `on`, actions run in order from top to bottom.

If LIBERA FX cannot read a line, it leaves the text intact and shows that line as a closed card. The rest of the graph opens normally; only export is stopped until the line is fixed.

To learn to read it line by line, see [LIBERA FX Carina](carina.md).

## Converting nodes to instructions {#converter}

Wire the graph the way that is easiest to read. There are no secret fast combinations of nodes to know.

When you export, the converter turns each node into one or more instructions. It then tidies the instruction list:

- It drops values that nothing reads.
- It computes equal values once, where the result stays the same.
- It assigns registers.

The converter never combines several nodes into one instruction. So each instruction leads back to one node, which helps when you debug. The tidied result lives only inside the `.lfxp` package; the graph in your project file stays exactly as you wrote it.

## Three VMs and one interpreter {#vms}

An effect needs no C++ build and no shader compile of its own. A new export plays at once in Live Preview, and no executable code is generated on the player's device.

This works because effects run on a **VM** through an **interpreter**. A **VM** (virtual machine) is a small software engine that runs a fixed set of simple instructions instead of native machine code. An **interpreter** is the program inside the runtime that reads those instructions one by one and carries them out. Every effect runs on the same interpreter shipped in the plugin.

LIBERA FX uses three small VMs:

| VM | What it runs |
| --- | --- |
| CPU | CPU Particle, Effect Graph, Render Graph |
| GPU | Particle (when **Runs on** is **GPU**), GPU Render Graph |
| Pixel | Procedural Textures and Procedural Materials |

The CPU VM processes many particles at a time, running one instruction after another across them. Core never creates threads of its own; the engine lends its own.

The GPU VM is a single compute shader that reads its instructions from a buffer. Most operations share one common formula between CPU and GPU, though small rounding differences between them are normal. A wrong value, such as a division by zero, never stops an effect on either of them: the node goes on with `0` or the nearest value that makes sense. On the CPU a warning also names the node.

A project can add its own operators with a [node pack](node-packs.md). When a node pack adds shader functions, the project makes its own copy of the interpreter, and makes it again when the pack changes.

## The .lfxp package {#package}

A shipped game loads effects without parsing project JSON, and rejects damaged or mismatched files before playback starts.

The `.lfxp` package holds numbers and binary blocks: the VM instructions, what is drawn, and the GPU work descriptions. The game reads no JSON when playing an effect.

Core validates a package once when loading it. If a package comes from a different version or is damaged, Core refuses it with a reason. After updating LIBERA FX, export your packages again.

## Core and the engine plugin {#core-and-plugin}

Simulation rules stay identical across engines, and engine plugins stay focused on engine-specific work.

**Core** is one C++17 library, the same in every engine. The plugins for Unreal Engine, Unity and Godot are reference implementations of the runtime plugin that connects Core to an engine.

| Part | What it does |
| --- | --- |
| **Core** | Decides time, Signals, births, particles, Fields, Topology, Constraint, draw order, distance and quality rules, and which GPU work to run. |
| **Engine plugin** | Supplies engine inputs (camera, transforms, delta time, meshes, scene depth), carries out the GPU work, and draws with the engine's materials and lights. |

## GPU work as a list {#gpu-work}

A bug fix or a speed-up in Core reaches every engine at once. If you integrate LIBERA FX into your own engine, you write one GPU executor instead of separate code for every feature.

Core never calls a graphics API directly. Each frame, Core writes a list of GPU work: which buffers and textures to use, which shader and kernel to run, which constants to pass, how many groups to dispatch, and in what order. One executor inside each engine plugin turns that list into commands for its graphics API.

```text
+------+     +-----------------------+     +-----------------+
| Core | --> | GPU work list (frame) | --> | Plugin executor |
+------+     +-----------------------+     +-----------------+
```

Sorting, GPU particles, Field and Constraint work, metaballs, ribbons, 2D and 3D fluids with their lighting, and procedural pictures all go through this list.

Some work stays in the plugin because each engine stores its data in its own way:

- reading scene depth,
- copying results into the engine's vertex buffers, instance buffers and textures, and
- issuing draw calls with the engine's materials and lights.

## Live Preview {#live-preview}

While you edit, you see the effect in the engine itself. Live Preview compiles the project as an export does and sends the package to a running engine. Because the engine's interpreter already knows how to run every instruction, a new export starts playing immediately without compiling C++ or shaders.

## Where to go on {#next}

| If you want to | Read |
| --- | --- |
| Integrate LIBERA FX into your own engine | [Integrate into your own engine](custom-engine.md) |
| Author and run particles on the GPU | [Particles on the GPU](gpu-particles.md) |
| Add your own operators with node packs | [Node packs](node-packs.md) |
| Check differences between the engines | [Engine differences](engine-differences.md) |
| Convert projects from the command line | [Batch conversion](batch-conversion.md) |
