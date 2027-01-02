---
title: Your Own Nodes
---

[Home](index.md) · [Particles on the GPU](gpu-particles.md) · [Particles](cpu-particles.md) · [Shader language](shader-language.md) · [Batch conversion](batch-conversion.md)

# Your Own Nodes

> **Audience:** Technical Artists and Programmers — add nodes that LIBERA FX does not have, and share them with the project.

A **node pack** is a folder in your project with nodes of its own. Choose how to write a node by what it needs:

| Write it as | Works in | Needs |
|---|---|---|
| [A formula](#own-gpu-nodes) | every engine, on Particle cards (GPU and [CPU](#own-nodes-cpu)), and Render Graphs | a text file |
| [Several lines](#own-node-files) | every engine, on the CPU and the GPU, in the places that you name | a text file for each node |
| [C# code](#own-code-nodes) | every engine, on Particle cards on the GPU | a DLL that you build and allow |
| [A shader function](#own-shader-nodes) | Godot and Unity, on Particle cards on the GPU | the project's shaders, written again after a change |

Start with a formula.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Try the sample {#sample}

The sample project `NodePack.Studio` has one pack with three nodes: **Pulse** (a formula, also on CPU particles), **Glow** (a formula that uses Pulse) and **Wobble** (a shader function).

1. Copy the folder `Samples/NodePack.Studio` to a place of your own. It is in the `Editor` folder of the download; on macOS it is inside the app, under `Contents/MacOS`. In the repository it is at the top.
2. In **Settings > Project > Projects and Folders**, make a profile. Set **Project node definitions directory** to the copy's `nodes` folder and **Project settings file** to its `project.lfxsettings`.
3. Open `effects/Pulse.lfxproj` and preview it in a [connected engine](production-workflow.md). The upper row is a Particle card on the GPU, the lower one on the CPU. Both use **Pulse** for the size, so they look the same.
4. Change the formula of **Pulse** in `nodes/fx/liberafx-node-pack.json` and save: both rows change.

`effects/Wobble.lfxproj` uses **Wobble** for the height and **Glow** for the brightness. It plays in Godot and Unity, after the steps under [A node with a shader function](#own-shader-nodes).

On the command line, from the copy's folder:

```
LiberaFxConverter batch effects out --nodes nodes --project project.lfxsettings
```

It writes a package for each engine, for example `out/Pulse.godot.lfxp`.

## A node as a formula {#own-gpu-nodes}


A formula makes a node from the built-in ones. Put a file named `liberafx-node-pack.json` in a sub-folder of the project's node folder:

```json
{
  "schemaVersion": 1,
  "id": "studio.nodes.fx",
  "version": "1.0.0",
  "operators": [
    { "id": "Pulse", "displayName": "Pulse", "typePolicy": "FloatUnary",
      "inputs": [{ "id": "time", "type": "Float" }],
      "graph": "0.5 + 0.5 * sin(time)" }
  ]
}
```

The first part of the pack's id is the project's owner name, here `studio`. Set it once under **Settings > Project > Node Packs**.

The node is now in the node search for GPU Spawn and Update and GPU Render Graphs. **Settings > Project > Node Packs** lists every pack in the folder with a checkbox. A pack is used as long as it is ticked. Untick it and its nodes are no longer offered; an effect that already uses one keeps the node, shows it marked, and does not convert until the pack is ticked again. A pack with a mistake shows the reason there. The choice is saved in the [Project settings file](editor-reference.md#servers-and-projects), so the team and the command line follow it too:

```json
"owner": "studio",
"nodePacksOff": ["studio.nodes.sky"]
```

`time` in the formula is the node's own input, not the effect's clock: wire **Time**, **Age** or anything else to it. A formula uses its inputs, numbers, `+ - * /`, the GPU functions that only depend on their inputs, and other nodes of the same pack. A node has at most 5 inputs. If a formula has a mistake, the message shows the line and marks the place.

Changing a formula of a pack changes every effect that uses it at the next conversion; the open preview follows at once. A [node file](#own-node-files) is different: it needs a restart of the editor. For a change in some effects only, add an input or a second node.

On the command line, add `--nodes` and `--project` ([Batch conversion](batch-conversion.md)).

## A node made by C# code {#own-code-nodes}

When a node needs a loop, a particle attribute or another decision that a formula cannot make, a C# DLL can build it from the built-in nodes. The DLL runs when an effect is converted, never in a game, so the node works in every engine.

1. Make a .NET 10 class library that references `LiberaFx.Nodes.Abstractions.dll`, which is beside the editor and the converter. It can use .NET and this file only.
2. Write one public class that says which code makes which node:

```csharp
using LiberaFx.Nodes;

public sealed class StudioNodes : IGpuNodePack
{
    public void Register(IGpuPackRegistry registry) => registry.Lower(new Ripple(), "Ripple");

    private sealed class Ripple : IGpuLoweringHandler
    {
        public void Lower(IGpuKernelBuilder kernel, IReadOnlyList<GpuNodeView> nodes)
        {
            foreach (var node in nodes)
            {
                var sum = kernel.Constant(0);
                for (var wave = 1; wave <= 4; wave++)
                {
                    var scaled = kernel.Add("libera.nodes.gpu/Mul", node.Inputs[0], kernel.Constant(wave));
                    sum = kernel.Add("libera.nodes.gpu/Add", sum, kernel.Add("libera.nodes.gpu/Sin", scaled));
                }
                kernel.Replace(node, sum);
            }
        }
    }
}
```

3. Copy the DLL into the pack's folder. In the pack's file, name it and write `"handler": true` instead of `"graph"`:

```json
"assembly": "StudioNodes.dll",
"operators": [
  { "id": "Ripple", "typePolicy": "FloatUnary",
    "inputs": [{ "id": "x", "type": "Float" }], "handler": true }
]
```

**A DLL is a program that runs with your permissions**, so LIBERA FX never starts one by itself. Tick **Allow … to run on this computer** under **Settings > Project > Node Packs**, and confirm the question that shows the file. Until then the nodes that need it are not offered and do not convert; the formula nodes of the same pack work.

- The permission is yours, on this computer. It is never saved in a project, so a project from somebody else cannot bring it along.
- It is for the file as it is now. After any change, also after your own build, you are asked again. Versions you allowed before keep their permission, so two projects can use two versions of a pack. Untick the box to take back the permission for the version that is shown. When the old DLL has already run, start the editor again to use the new one.
- On the command line, name the pack and the SHA-256 of its DLL: `--trust-pack studio.nodes.fx=<sha256>`. Without it no DLL runs. The message of an effect that needs one shows the exact text. A permission given in the editor does not count there.

A node made by a DLL cannot be used in a formula, and it has inputs only, no settings of its own.

### The sample with C# code {#code-sample}

The folder [`Samples/NodePack.Studio.Handler`](https://github.com/Libera-Works/LiberaFX/tree/main/Samples/NodePack.Studio.Handler) in the public repository, not in the download, is the project of the steps above, with an effect. Its node **Ripple** adds four waves. It is a pack of its own, `studio.nodes.code`, so the [sample project](#sample) also works without it. You need a copy of the repository, your copy of the sample project and the .NET 10 SDK.

1. Build it, in the repository's folder: `dotnet build Samples/NodePack.Studio.Handler -c Release`. Its folder `bin/Release/net10.0` is now the finished pack: `StudioNodes.dll` and `liberafx-node-pack.json`.
2. Copy these two files into a new folder `nodes/code` of your copy, and `effects/Ripple.lfxproj` into its `effects` folder.
3. In **Settings > Project > Node Packs**, tick **Allow StudioNodes.dll to run on this computer** and confirm.
4. Open `effects/Ripple.lfxproj` and preview it in a connected engine: a row of particles moves up and down in the shape of the four waves.

On the command line the permission is part of the command. Run it without `--trust-pack` first: the message shows the text to add, with the SHA-256 of your DLL.

```
LiberaFxConverter batch effects out --nodes nodes --project project.lfxsettings --trust-pack studio.nodes.code=<sha256>
```

## A node with several lines {#own-node-files}

A formula is one line. A node with several lines, such as one that uses a value twice or reads the particle, is a **node definition file** in the pack's folder `nodes`. It works in every engine, on the CPU and on the GPU, like a node of LIBERA FX. This one keeps a number below a limit without a hard edge:

```json
{
  "schemaVersion": 1,
  "typeId": "5b0d3a1e-8c5f-4f0e-9a53-2f4f5f2f6a10",
  "namespace": "studio.nodes.fx",
  "kind": "SoftLimit",
  "name": "Soft Limit",
  "group": "Studio",
  "portType": "Float",
  "portCategory": "Parameter",
  "places": { "default": "usable", "gpuRender": "usable", "gpuStage": "usable" },
  "inputPorts": [
    { "id": "number", "name": "Number" },
    { "id": "limit", "name": "Limit" }
  ],
  "parameters": [
    { "id": "number", "name": "Number", "type": "float", "defaultValue": 0 },
    { "id": "limit", "name": "Limit", "type": "float", "defaultValue": 1 }
  ],
  "content": [
    "Number : input Scalar",
    "Limit : input Scalar",
    "",
    "size = max(Limit, 0.000001)",
    "output Value = Number * size / (size + abs(Number))"
  ]
}
```

Save it as `nodes/SoftLimit.json` beside `liberafx-node-pack.json`. In the project this is, for example, `nodes/fx/nodes/SoftLimit.json`.

- `content` has the lines, in the [text form of effects](carina.md). `Number : input Scalar` is the input with the id `number`. The name of an input or an output starts with a capital there.
- `namespace` is the pack's `id`. An effect saves the node by it, so a missing pack can be named.
- `typeId` is a UUID that no other node has. Two nodes with one `typeId` or one name are an error that shows both files. A content and a formula with one name are an error too.
- `places` says where the node can be used. Leave out what does not fit.
- A pack with such files needs no `operators`. Everything else about a pack is the same: untick it, and its nodes are gone too.
- **After a change in a node file, restart the editor.** Until then the editor and its preview use the node as it was loaded, and the editor shows a message with the name of the file. The command-line converter reads the changed file at once.
- A project archive does not contain the node. It lists the pack, and you copy the pack's folder.

## The same node on CPU particles {#own-nodes-cpu}

A pack's node runs on the GPU only until you say how the CPU computes it. In a CPU particle stage, an Effect Graph or a CPU Render Graph, a GPU-only node is an error that says what to add.

**For a formula**, add `"cpu": "graph"`. The CPU then plays the same formula, with the same value as on the GPU. Nothing has to be built.

```json
{ "id": "Pulse", "typePolicy": "FloatUnary",
  "inputs": [{ "id": "time", "type": "Float" }],
  "graph": "0.5 + 0.5 * sin(time)", "cpu": "graph" }
```

The node is now in the node search of the Effect Graph, Spawn and Update (both CPU and GPU), and Render Graphs, in a group with the pack's name. Its ports are the operator's inputs, with their names, types and default values. LIBERA FX makes it from the pack's file each time, so there is no second file to keep in step. When you add, remove or rename an input, start the editor again.

- Effects save the node by the pack's `id` and the operator's `id`. Do not change these two when effects use the node.
- The inputs and the result must be `Float`, `Float2`, `Float3` or `Float4`. A formula with another type runs on the GPU only.
- A formula without `"cpu"` is a node too, for GPU Spawn and Update and GPU Render Graphs only.

**With a node definition file of your own** you choose the node's name, ports and texts yourself. Put the [file](editor-reference.md#servers-and-projects) into the node folder, with `Float`, `FloatX2`, `FloatX3` or `FloatX4` ports, for example `Studio.Pulse`, and name it in the pack: `"renderNodes": ["Studio.Pulse"]`. Your file is then used and no node is made. A file that effects already use must stay, because they save its `typeId`.

**For a node made by C# code or with a shader function**, write a C++ version as a [custom node](engine-integration.md):

1. Write its node definition file with a `"runtime"`, and name it in `"renderNodes"`.
2. Put its `typeId` into `"cpu"`: `"cpu": "5d1c2a40-…"`.
3. Register the C++ node in the game, as for any custom node. The two versions are yours to keep equal.

`"cpu": "graph"` does not take `random`, whole-number (`Int`, `UInt`) maths, or a noise seed that comes from an input; the message marks the place. The editor cannot run your C++: such a node has the line **Runs the game's C++ code** on its card, the editor does not measure an effect that uses it, and you preview the effect in an engine project that registers the node.

## A node with a shader function (Godot and Unity) {#own-shader-nodes}

When a formula is not enough, a node can call a function that you write in shader code. This works in Godot and Unity, in Spawn and Update when **Runs on** is **GPU**; see [engine differences](engine-differences.md). Use a formula where you can: it works in every engine and needs none of these steps.

1. In the pack's file, write `"lsl": "StudioWobble"` instead of `"graph"`. `typePolicy` is `FloatUnary` or `FloatBroadcast`, with 1 to 4 `Float` inputs.
2. Put the function into a `.lsl` file in the pack's `shaders` folder: `float StudioWobble(float time, float speed) { ... }`. Its name starts with the project's owner name (`studio` gives `Studio`). It gets numbers and gives a number; it cannot read particles or textures.
3. Write the shaders of the project: `LiberaFxConverter shaders --project project.lfxsettings --nodes <folder> --engine godot --outdir <folder in the Godot project>`, or `--engine unity --outdir <folder>`, where the folder is named `Resources` and is under the Unity project's `Assets`.
4. Godot: set the project setting `libera_fx/shaders/project_interpreter` to the `libera-interpreter.lfxshaders` it wrote. Unity finds its three files by name: `LiberaProjectGpuParticle.compute`, `LiberaProjectGpuParticleD3D12.compute` (the same shader for Direct3D 12) and `LiberaProjectShaders.bytes`. Keep all three. An exported game gets what it needs of them.

**How long Unity compiles this shader** when a function changed depends on the project's graphics API. The wait comes when the first GPU effect plays after the change. On our computer:

| Graphics API | Time |
|---|---|
| Direct3D 12 | about 3 seconds |
| Direct3D 11 | 3 to 4 minutes |
| Vulkan | 9 to 11 minutes |

On Direct3D 12 Unity uses its newer compiler (DXC) for this shader. The particles are the same, up to rounding. The graphics API is set in **Project Settings > Player > Other Settings > Graphics APIs for Windows**. A game that is built for several of them waits for each. A file that did not change is not written again, so nothing compiles then. **Godot needs about 5 seconds** when the first GPU effect plays, the same as without functions of your own. Trying out a curve is quicker as a formula: a changed formula compiles no shader.

**A mistake in a function** can be found before the engine sees it, on Windows (x64). This needs Microsoft's shader compiler (DXC), which is not part of LIBERA FX. In **Settings > Project > Node Packs**, choose **Get the compiler…**: a window shows where it comes from, its size, its licence files and the folder in your user data where it is kept, and downloads it when you choose **Download** (32.5 MB). On a computer without internet, choose a file that you downloaded elsewhere. **Remove the compiler** on the same page deletes it.

With it, the pack's card on that page and the command of step 3 name the function, the file and the line, and the command writes nothing. Only the functions are compiled for this, which takes about 0.1 seconds. Without it, nothing is checked; the page and the command say so, and the command writes the files as usual. The converter never downloads anything. Godot has a compiler of its own and can still refuse a function that passes the check.

In the engine, a function that does not compile is one error with the pack's file and line. Effects that use the pack's functions are then refused, and all others play. After an update of the LIBERA FX plugin, an error may ask you to do step 3 again.

The function is in the game's shaders, not in the effect. After a change, this is what you have to do:

| Changed in the pack | Existing effects | To do |
|---|---|---|
| The code of a function | play with the new code | write the shaders again (step 3) |
| Another node of the pack | play as before | write the shaders again |
| The inputs of a node (added, removed, renamed, moved) or its `typePolicy` | are refused, the message names the node | write the shaders again and export the effects that use the node |
| A node removed or renamed | are refused, the message names the node | change the effects that use it |

When an effect plays with a function that changed since its export, the engine's log has one line for the pack, with both versions. It is not a warning. The effect's statistics list its packs and mark the changed ones: `node_packs` of `get_statistics()` in Godot, `NodePacks` of `Statistics` in Unity. To make the line go away, export the effects again. Raise the pack's `version` when you change it: LIBERA FX does not compare versions, but the messages show them.
