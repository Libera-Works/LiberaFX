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

**Parameter** pins carry typed data, such as a Scalar, Vector3, Color, or Matrix.
**Signal** pins carry execution events, not numeric values. Connect compatible
pins. When the types differ and there is one way to convert, the wire puts the
conversion node in by itself: a Scalar to a Vector3, a Vector4 to a Color, an
Int to a Scalar. The Node List and the node search leave these nodes out. To
place one yourself, drop the wire on empty canvas and choose it from the
candidates. When there are several ways, such as a Vector3 to a Scalar, choose a
node such as **Break Vector3**. To fan out a Signal, insert **Sequence** and connect one destination
to each output. A Signal input can receive multiple independent arrivals.

Try this on a copy of [Fireworks](fireworks.md): find the Delay between Sequence
and Launch, change its duration, and replay the same time range. The second rocket
moves while the first remains at ignition.

Nodes that define variable pins (such as **Ribbon Point List**) show
**+** / **-** controls on both the node and the inspector. Increasing the count
adds numbered pins up to the node's limit; decreasing it also disconnects any
edges on the removed pins.

## Write a formula in a number field {#formulas}

A value that follows a short calculation needs no cards of its own: write it in the field.

![A Position with a formula: its value now, a small curve and the range below the field](images/editor/formula-field-en.png)

1. Point at the row and press **fx**. The numbers become one formula, such as `vector3(0, 6, 0)`.
2. Change the text, for example to `vector3(0, sin(time * 4) * 3 + 5, 0)`. The effect follows while you type.
3. Press **fx** again to go back to numbers. The value of this moment stays in the field.

For one of X, Y, Z and W, type `=` first in its box, such as `=sin(time) * 3`. The other boxes stay numbers. In a field with one number, `=` works like **fx**.

- **Below the field** stands the value now. While you point at the row or type, a small curve shows one second before and three seconds after it, with the lowest and the highest value of each axis. A value that needs a playing effect, such as the age of a particle, has no number here.
- **What you can write:** numbers, `+` `-` `*` `/`, brackets, `time`, and every node that gives a value, by its call name, such as `clamp(time, 0, 1)`.
- **Other cards:** write the name of a card to read its output, and `limits.max` to read the number **Max** on the card `limits`. A thin dotted line shows which output a formula reads. When you change the number, the formula follows.
- **The list:** it opens while you type and holds the words with your letters that fit there, each with a few words that say what it does. **Tab** or **Enter** takes a word, **Esc** closes the list, **Ctrl+Space** opens it. Inside the brackets of a call you see its arguments.
- **A mistake** is said below the field in red. The last formula without a mistake plays on until the text is right.
- **Right-click fx** for **Expand to nodes**, which makes ordinary cards of the formula, and to show each number in its own box again.

A constant such as **Vector3** takes a formula too, and keeps its look and its wires.

Each calculation in a formula is one ordinary node, so a formula costs the same as the cards would. For a calculation of several steps, use a [Code node](code-node.md). To write the text of whole graphs, see [Carina](carina.md).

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

![F-Curve pane with a curve of four keys, the second one selected](images/editor/f-curve-en.png)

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
  On a Particle card the matrix is a value for its stages: use it in Spawn, with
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

Projects and modules are saved in [a form that you can read](#the-project-file). A file of an earlier version is converted when you open it.

- **The file on disk stays as it was until you save.** The title of the project shows that it has a change to save.
- **The first save keeps the original beside the new file**, as `<name>.v1.lfxproj~` (a module: `.v1.lfxgroup~`). It is never written over.
  To go back, rename it. If your projects are in version control, add `*.lfxproj~` and `*.lfxgroup~` to its ignore file.
- **An earlier version of LIBERA FX cannot open the new file.** Move everyone who works on the same effects at the same time. To convert a whole folder at once, use
  [`upgrade`](batch-conversion.md#upgrade).
- **Nodes that no longer exist** open as [unknown nodes](troubleshooting.md#a-node-shows-unknown-node). They keep their settings, their
  wires and everything inside, also when you save. You cannot export the effect until you replace or delete them. The
  [release notes](release-notes.md) of each version say what to use instead.
- **Values that nothing reads any more** are taken out, and a list of them opens with the project. The effect plays as before.
- **Undo steps from 2026.12.583 and earlier are left out**, and a message says so. The original beside the new file still has them for the old version.

A project from a newer version does not open. The message says so.

## The project file and version control {#the-project-file}

A project (`.lfxproj`) and a module (`.lfxgroup`) are JSON files in which every graph is a list of lines. **One node is one line:**

```json
"main": {
  "code": [
    "time = time()",
    "oneHitEveryTwoSeconds = time * 0.5",
    "timeSinceTheHit01 = fraction(oneHitEveryTwoSeconds)"
  ],
  "layout": {
    "time": {"x":-1500,"y":560,"title":"Time"},
    "oneHitEveryTwoSeconds": {"x":-1240,"y":560,"title":"One hit every two seconds"}
  }
}
```

| Part | What it holds |
|---|---|
| `code` | The nodes, their values and their wires. The name before `=` is the name of the line; another line uses it to take the value |
| `layout` | Where the card stands and its title |
| `data` | What does not fit into a line, such as curves and long text |
| `comments` | The comments of the graph |
| `ids` | The ids by which a game and the engine plugins find a node. Leave them as they are |

A graph inside a node stands under the path of the names, such as `Fountain/update`.

**Compare in Git.** A changed value is one changed line in `code`, and a moved card is one changed line in `layout`. For a picture of both graphs use
[Revision history and graph diff](editor-reference.md#revision-history-and-graph-diff).

**Merge in Git.** Changes in different lines usually merge by themselves. The Undo history in the file does not: two people who saved the same effect always get a conflict there.
For shared effects choose **Do not save the history** under **For everyone in this project** ([Undo history](editor-reference.md#undo-history)).
A file that still has conflict markers does not open, and the message names their line. Solve the conflict in a text editor and open the file again.

**Edit in a text editor.** You can change a value or a wire in `code`. Two things to know:

- Another name before `=` makes a new node, and a value that a game sets on the old one is not found any more. To change only what the card says, change its `title`.
- A line that LIBERA FX cannot read opens as [a closed card](troubleshooting.md#line-not-read) and is saved as you wrote it.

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
