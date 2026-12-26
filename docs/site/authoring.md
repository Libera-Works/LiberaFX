---
title: Graph Authoring Guide
---

[Home](index.md) · [Editor reference](editor-reference.md) · [Built-in nodes](node-reference.md)

# Graph Authoring Guide

> **Audience:** Effect Artists & Designers — understand Effect Graphs, Signals, Spawnable scopes, and world placement.

New to node graphs? Start with [nodes, pins, and Signals](glossary.md#graphs).

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Connect values and signals

**Parameter** pins carry typed data, such as a Float, Vector3, Color, or Matrix.
**Signal** pins carry execution events, not numeric values. Connect compatible
pins. When the types differ and there is one way to convert, the wire puts the
conversion node in by itself: a Float to a Vector3, a Vector4 to a Color, an
Int32 to a Float. The Node List and the node search leave these nodes out. To
place one yourself, drop the wire on empty canvas and choose it from the
candidates. When there are several ways, such as a Vector3 to a Float, choose a
node such as **Break Vector3**. To fan out a Signal, insert **Sequence** and connect one destination
to each output. A Signal input can receive multiple independent arrivals.

Try this on a copy of [Fireworks](fireworks.md): find the Delay between Sequence
and Launch, change its duration, and replay the same time range. The second rocket
moves while the first remains at ignition.

Nodes that define variable pins (such as **Ribbon Point List**) show
**+** / **-** controls on both the node and the inspector. Increasing the count
adds numbered pins up to the node's limit; decreasing it also disconnects any
edges on the removed pins.

## Use time, curves, and lifetime

- **Time** follows the current scope; inside a Spawnable instance it is local to
  that instance. **Effect Age** reads the whole effect's time. For something that
  begins with the effect, use **Instance Age**: it is also right when another effect plays this one later.
- **F-Curve** maps an input to a numeric value. Use it for animation, not to
  keep an effect alive. Select the curve in the inspector and edit keys in the F-Curve panel.
- **Life Time** sets the lifetime deadline. Reaching it does not mean every
  child or pending continuation is already gone. Use the appropriate natural
  end or force operation for the scope you intend to stop.
- **Timeline** Signal keys are timed arrivals. Keep the distinction between
  the graph's authored keys and the editor's playback range, speed, and loop.

![F-Curve editor pane for shaping parameter curves over time](images/editor/f-curve-en.png)

## Choose a group

| Need | Use |
| --- | --- |
| Organize reusable graph logic and expose selected pins | **Graph Group** and its Group Input / Group Output nodes |
| Spawn independent child instances with local clocks and lifetime | **Spawnable Group** and its Spawn input/output boundary |
| Share a reusable revision | A Group asset in the active project's Group directory; inspect upgrades before applying them |
| Use a bundled motion or orientation building block | Open the Node List and browse the standard groups; inspect their exposed ports before connecting them |

Do not use a normal Group as an instance generator. A locked shared asset protects
its definition, not the exposed values you set on a particular instance.

<span id="world-placement"></span>
## Place the effect in the world

![Signal wires vs Parameter wires and world placement with Owner Matrix](images/diagrams/authoring-world-placement.png)

Unlike tools with an automatic scene-tree hierarchy, LIBERA FX **separates
simulation/lifetime from rendering transforms**. A **Spawnable Group** is an
instance and lifetime scope, not a transform parent: placing a particle system
or Direct Draw inside a Spawnable Group does not automatically inherit a parent
position or rotation.

Nothing is placed at the game object implicitly. An unconnected **Emitter
Matrix** or **Draw Matrix** is the world origin, also inside a Spawnable Group
and wherever the effect plays ([Large worlds](large-worlds.md#the-effect-origin)).
To follow the actor, node or GameObject that plays the effect, wire
**Owner Matrix**:

- CPU and GPU particles: **Owner Matrix → Emitter Matrix**. Particles are then
  simulated in world space, so World Fields and topologies see world positions.
  On a CPU Particle the matrix is a value for its stages: use it in Spawn, with
  **Emitter Input** or with **Follow emitter** in Emit from Shape. If no stage reads
  it, the particles stay at the effect's origin, and **Graph problems** says so.
- Fluid 2D, Fluid 3D and Direct Draw: **Owner Matrix → Draw Matrix**. A Direct Draw
  that only draws a ◆ topology of such particles or of shared points leaves its Draw
  Matrix unconnected: these points are already in the world, and every point takes one Draw Matrix, its
  drawer's ([Ribbon](ribbon-renderer.md)).

You can place Owner Matrix anywhere (the effect graph, Graph Groups, Spawnable
Groups at any depth) and as many times as you like; they all read the same
owner. The engine updates it from the owner every frame, and inside
a Spawnable Group it always reads the current value. World Field reads and
writes use each system's own Draw Matrix; a ◆ topology is placed by the Draw
Matrix of whatever draws it (the system's own Ribbon renderer, or a Direct Draw). The bundled
samples are wired this way.

To pass any other matrix into a Spawnable Group, add a **Spawn Input (Matrix)**
inside it: the group gets a Matrix pin, which also works through nested
Spawnable Groups. **Capture at spawn** keeps the value from when the instance
was spawned; **Live** reads the parent's value before each update. Unconnected,
it is the identity matrix.

## Open a project from an earlier version

A project from an earlier version of LIBERA FX opens in today's form. A window lists what changed, what you should check, and which
nodes could not be converted. The file on disk stays as it was until you save.

- **The original is kept.** The first save puts it beside the project as `<name>.v<version>.lfxproj~`. Unity, Unreal, Godot and the
  LIBERA FX tools do not read a file with this name. Your version control has the original already, so add these lines to its ignore file:

  ```text
  *.lfxproj~
  *.lfxgroup~
  ```

- **A node that could not be converted** becomes a closed card. It keeps its wires and everything inside, and says why. You can edit and
  save the project, but not export it until you replace or delete the card. A later version tries it again when you open the project.
- **The Undo history stays.** An old step is converted when you go back to it. **Save As** into another folder may convert many steps at
  once when the project has Effect nodes; the status line counts them.
- **Copied nodes** from an earlier version are converted when you paste them.

A project from a newer version does not open. The message says so.

## Move from graph to engine

Save source projects as `.lfxproj`. The editor's **File → Export VFX...** produces a
`.lfxp` effect package; the [batch converter](batch-conversion.md) writes the
same package for simple and Spawnable graphs alike. Engine meshes, materials and
textures stay in the engine project: the package names them and the engine
resolves them when it plays. [Procedural models, textures and materials](procedural-resources.md)
are generated by the effect and need no engine asset.
Use an engine SDK from the same release as the editor. The compiled `.lfxp` package is the single supported format for production playback and Live Preview.
Named root or instance Game I/O is distinct from internal graph connections.
See [Engine integration](engine-integration.md) for installation, output events,
and extending your effect with script actions or C++ nodes.
If playback fails, see [Troubleshooting](troubleshooting.md).

## Next steps

- [Start, sequence and end work with Signals](signals-and-lifecycle.md).
- [Build Graph Groups and Spawnable Groups](groups.md).
- [Draw one item without particles (Direct Draw)](direct-draw.md).
- [Exchange values and Signals with the game (Game I/O)](game-io.md).
- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
