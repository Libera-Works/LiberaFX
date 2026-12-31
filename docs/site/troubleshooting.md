---
title: Troubleshooting
---

# Troubleshooting

Start with the symptom that matches your result. Change one setting at a time and
replay the same short range. Find panels in [Windows and panels](editor-reference.md).

## The timeline moves, but nothing appears

![Troubleshooting checklist when nothing appears: preview connection, log errors, rate/burst/life, bindings, Emitter/Draw Matrix, and signals](images/diagrams/troubleshooting-checklist.png)

1. Check the engine preview connection. The graph timeline can run without a renderer. An engine on another computer connects only after you [allow it in the settings](production-workflow.md#other-computer).
2. Check the engine viewport, camera position and effect scale, not just a connection badge.
3. Open **Log** and resolve the first compilation, shader or missing-resource error.
   Unreal compiles the shaders of a material the first time you use it. Until they are ready, the effect does not
   show, or its models are grey. This can take minutes on a busy computer. The Output Log names the material, and
   `stat LiberaFX` shows **Materials still compiling**. Wait; you do not need to play the effect again.
4. Check particle capacity, emission rate/burst and lifetime. A zero rate with no burst emits nothing.
5. Check texture/material bindings. A local image preview does not import the image into an engine.
6. Check that the effect is where the camera looks. An unconnected **Emitter Matrix** or **Draw Matrix** is the world origin, not the actor's position.

Follow [Connect and deliver](production-workflow.md) for connection and binding steps.

![Log panel for inspecting compilation, shader, and missing-resource errors](images/editor/log-en.png)

## Two pins will not connect

Connect an output to a compatible input. Value pins carry data; orange Signal pins
trigger work. Use an explicit conversion node for different value types, and
**Sequence** to send a Signal to several destinations. See [Graph fundamentals](authoring.md).

## A particle setting has no effect

- Open **Spawn** for initial values, **Update** for ongoing motion and the renderer cards for appearance.
- Connect CPU setters to the stage event. Placing a setter alone does not execute it.
- Spawn changes apply to new particles. Stop and replay to compare initial settings.
- Set how many particles are born in the **Emission** card: **Emitter Rate** for a steady stream, **Burst** for bursts.

Use [the fountain exercise](first-fountain.md) to check each stage separately.

## The effect stays at the world origin or does not follow its actor

No engine moves an effect to its actor implicitly. Wire an **Owner Matrix** node:

- CPU and GPU particles: **Owner Matrix → Emitter Matrix**.
- Fluid 2D, Fluid 3D and Direct Draw: **Owner Matrix → Draw Matrix**.

Owner Matrix can be placed in the root graph, Graph Groups and Spawnable Groups as often as needed.
The standard modules **World CPU Particle** and **World GPU Particle** have an **Emitter Matrix** input for it.

## Particles look like plain squares, or a texture does not appear

Renderers have no texture pin. Connect the texture to a material (for example a
**Procedural Texture** into a **Procedural Material**'s **Texture 0**, or an engine material),
then connect the material to the renderer's **Material** pin. Also check the renderer's
[Render Graph](render-graph.md): its size, color and alpha decide what is drawn.

## A texture animation is not playing

Select the Particle card (running on CPU or GPU) or Direct Draw and choose **Apply to selected node** in the
**Sprite Animation** pane. The animation is stored on its Sprite renderer, and the material plays it:
the built-in Sprite material does so by itself; your own material must read the flipbook values.
FPS, range and loop come from that editor. The texture bound in the engine must have
the same pixel size. See [Sprite Animation](sprite-animation.md).

## The effect ends or loops too soon

The preview range/loop and **Life Time** serve different purposes. Check both.
Continuously running root **Particle** (GPU) / Fluid 2D effects also need the appropriate
**End automatically when idle** setting (click empty space in the root Effect Graph: the inspector's **Effect lifetime** card);
spawned effects need a Spawn Signal and lifetime.
See [time and lifetime](glossary.md#time).

## The exported effect does not play

Use the editor, converter and SDK from the same release. Export an executable
`.lfxp`, then import/load it and assign engine resources. A `.lfxrm` is a Resource
Identity diagnostic manifest, not a playable effect. Keep the original `.lfxproj`
when investigating an export failure.

If the message says that GPU node pack `libera.nodes.gpu` does not match the engine's
shaders, the package and the plugin come from different versions. Export the effect
again with the editor or converter of the plugin's version.

If the message says that a procedural model is from an older converter, the package was
exported with an older version of LIBERA FX. The same is true when an effect that emits from
a Procedural Model does not start and reports `UnsupportedBinary`. Open the `.lfxproj` and
export it again, or convert the project folder again with the command line converter.

See [release notes](release-notes.md) and [batch conversion](batch-conversion.md).

## An engine cannot connect, or its resource list is empty

Check the selected engine/project and reconnect after restarting either editor.
Browsing capabilities differ by engine. An empty engine catalog does not imply
the document has no local resources. Follow [your engine's steps](production-workflow.md)
rather than copying another engine's binding names.

## Godot exits with an access violation on the first command-line import {#godot-first-import}

On a project whose `.godot` folder does not exist yet (a fresh checkout, a CI build), the first
`godot --headless --import` (or `--editor --quit`) can end with exit code `-1073741819` (`0xC0000005`, access
violation) instead of 0. This is a Godot bug, not LIBERA FX, and it happens on Godot 4.7.2 as well as 4.8, so an
older Godot does not avoid it: any GDExtension that registers a class, loaded
for the first time during that run, makes Godot crash while it quits. The import itself has finished, and the
`.godot` folder is complete. Opening the project in the editor is not affected.

* Run the import again: the second run exits with 0.
* Or, before the first import, create `.godot/extension_list.cfg` with this one line, so Godot loads the extension
  at startup:

  ```
  res://addons/liberafx/liberafx.gdextension
  ```

## A finished Unity game crashes when it quits on Direct3D 12 {#unity-d3d12-quit}

A game built with Unity 6.3 can end with exit code `-1073741819` (`0xC0000005`, access violation in `D3D12Core.dll`) after everything
else has finished: the game has run normally and `OnApplicationQuit` has been called. This is a Unity bug, not LIBERA FX. It also
happens in a project without LIBERA FX, with one ordinary quad.

Unity keeps the Direct3D 12 pipelines of the earlier starts in `%TEMP%\<Company Name>\<Product Name>\dx12_pso_cache_lib.bin`. When a
shader in that file is used with other render states only, for example another blend mode, Unity crashes while it quits.

* Delete the file and start the game again. It can come back when the game shows other things in its next start.
* Or put Direct3D 11 first in **Project Settings > Player > Other Settings > Graphics APIs for Windows**.

## An effect looks one frame behind when the camera turns back to it

Renderer cards that no camera drew for 2 frames are skipped (the simulation keeps running), and the first frame back
can show the card as it was last built. To check whether that is what you see, turn the skip off: `bSkipUnseenDraws`
(Unreal), **Skip Unseen Draws** (Unity) or `skip_unseen_draws` (Godot). Each engine lists every card's state, including
`skipped (not visible)`; see [Draws the engine did not draw](engine-integration.md#unseen-draws).

## A card says "Line that cannot be read" {#line-not-read}

A line of [the project file](authoring.md#the-project-file) is wrong, for example after an edit in a text editor or a merge. The project opens all the same:
the card shows the line and the reason, and the Log names the graph and the line number. Everything else works, but **Export VFX** stops at this card.
When a node cannot do without that line, its own card is closed as well.

Saving keeps the line as it is. Correct it in a text editor and open the file again, or delete the card and build that part anew.

If the whole file is not valid, for example because its end is missing or a merge left conflict markers in it, it does not open. The message names the line.
Correct it there, or take the last good file from version control.

## A node shows "Unknown node"

The project uses a node whose definition is not installed here, for example a
custom node from another machine or a type that was removed. LIBERA FX still
opens the project and keeps that node whole: its original type (shown on the
node), parameters, wires and child graph are saved unchanged, so nothing is lost
if you save.

You can edit everything around it, but **Export VFX** reports which unknown
nodes are left. To fix it, install the node's definition and reopen the
project, or replace the node with an installed type. Replacing keeps the
node's name, position and the parameters that match; wires follow ports with
the same id or name, and the wires that find no port are listed (you can also ask AI Chat or an MCP client to replace it).

A node from a node pack that is not installed, or that does not have that node, shows the same mark in Spawn, Update, Render Graphs and Effect Graphs. Its settings and wires are kept in the same way, and **Export VFX** stops and names the card, the node and the pack.

[![The Update of a Particle that runs on the GPU, with a node whose node pack is not installed](images/editor/gpu-missing-operator-en.png)](images/editor/gpu-missing-operator-en.png)

<span id="missing-asset"></span>

## A model, material, texture or renderer "was saved by an older preview" {#procedural-graphs}

LIBERA FX is a preview, and projects of older previews are not carried over. The message names the node. Make that part again:

- **Its stages were a list.** Procedural Models, Textures and Materials are now graphs of nodes. Put a new node in place of the old one.
- **It kept Alpha or Additive on the renderer.** Only the material decides how it blends. Put a new renderer in place of the old one,
  and choose the blending in its Procedural Material.
- **It is a noise of an older preview** (Value Noise, Gradient Noise, Cellular, Cell Edges, Fractal, Ridged or Curl). Use
  [Noise or Curl Noise](procedural-resources.md#noise). Every noise now tiles, so a small Scale repeats: for a coarse
  noise, use Scale 16 and a Transform UV of 0.1 to 0.2 in front of it.

A package that is refused with "export the effect again" needs only a new export.

## "A project saved by an older preview has a number here" {#custom-slots}

A custom attribute is now chosen by its name, not by a number. This concerns **Render Particle Custom** and the links under
**Particle values → Material**, and on CPU particles also the numbered pins of the stage cards and the cards that read and write
one. The error points at the card.

* **On the GPU:** choose the attribute in the list: 0, 1 and 2 were `Custom0`, `Custom1` and `Custom2`.
  These are attributes like your own now: you can rename or remove them, and a new Particle card does not have them.
* **CPU particles:** add the attributes to the particle first ([Give particles values of your own](cpu-particles.md#custom-attributes)),
  then wire the new pins and place **Particle Custom Attribute** or **Set Particle Custom Attribute** instead of the old cards.

A material link that took two or three numbers at once now needs one attribute with as many values.

## "The material parameter … has no link" {#particle-param-link}

A Procedural Material on a particle's card has a **Particle Param** that finds no value. Without a link it reads the
attribute with its own name and the same number of values. Choose a value in the card's Inspector, under
**Particle values → Material**, or add that attribute to the particle and write it in **Spawn**. On the CPU, a Particle card can also write the value with a **Set Material Param** node of that name and **Type**. A Ribbon card on the CPU always
needs the link or that node. A Metaball card has
no particle values for its material: take the Particle Param out of that material.

## An old GPU operator "has no pack name" {#gpu-operator-names}

Projects saved by an older preview version stored legacy GPU operators without the name of their node pack (`Add` instead of `libera.nodes.gpu/Add`), and the message names the card, the node and the operator. Convert the project before opening it with this script (Python 3). It is in the LIBERA FX repository, and the
[release page](https://github.com/Libera-Works/LiberaFX/releases) has it as a
download that runs by itself (leave out `Tools/` then):

```
python Tools/Convert-GpuOperatorNames.py --dry-run "C:\FX\Source"
python Tools/Convert-GpuOperatorNames.py "C:\FX\Source"
```

It takes files or folders and changes only these names. `--dry-run` lists the changes
and writes nothing. Keep a copy of your projects before you convert them.

## "The effect stopped at …" {#effect-stopped}

While an effect plays in a connected engine, a node could not run, and the effect ended. The status bar names the
card and the reason, for example a file from a newer version or not enough memory. A wrong number alone never
ends an effect ([The effect plays on with 0](#value-replaced)). Press **Show the node**: the graph with the card opens, and the card is marked.

- *At "Divide"* is the card itself. *In or beside "Divide"* means a step that LIBERA FX added there: look at the values that go into the card.
- When the text names no card, the error is not in the graph; look at the engine's log.

"The project contains invalid node parameters" comes before the effect plays. It names the card, the parameter and the value it does not take.

## "The effect plays on with 0" {#value-replaced}

A wire brought a value that the card does not take, for example a burst of 5.5 particles or a Lifetime below 0, or a calculation has no result, for example a division by 0. An effect
never ends for that, in the editor or in the game. It goes on with the nearest value that makes sense, and the CPU and the GPU take the same one:

| Value | The effect takes |
|---|---|
| A number of births or loops that is not whole | The number rounded down: 5.5 is 5 |
| A rate, burst, Lifetime, Age, Size, Delay, Life Time or the size of a start shape below 0 | 0 |
| A number of all births so far that goes back | No births in that frame; it counts on from the new number |
| More births than there is room for | As many as fit. The rest counts as dropped |
| A **Stream** outside of 0 to 1000 | The nearest one |
| A division by 0, the square root or the logarithm of a number below 0, a result that is too large | 0 |
| A whole number (**Int**) beyond 2,147,483,647, a **Seed** that is not whole | The nearest one |
| A rotation of only zeros, an axis without a length | No rotation |
| Signals that start each other without end, or too many nodes in one step | What was left of them in that step is lost. Start fewer in the same moment, or put a **Delay** between them |

The status bar names the card and the reason. Press **Show the node** to go to it. The log of the game has the same text once for each
card, with the name of the Spawnable Group. If the result is what you want, put a **Floor** or a **Max** with 0 before the pin, and the text is gone. A division by 0 often happens in the first
frame, where a time or a speed is still 0: a **Max** with a small number before the divisor helps. A division that a **Select** does not choose is not told.

## An asset shows "Missing asset"

An engine asset, texture or mesh that the effect uses cannot be found: a local
file that is gone, or an engine path that the connected engine says it does not
have (for example after the asset was renamed or the project moved to another
game). The project still opens and the reference stays exactly as authored, so
saving loses nothing; you can fix it later.

- The Inspector shows **Missing asset: <path>** under the parameter, and the
  **Graph problems** window lists the node (and the group or Spawnable Group that
  holds it).
- **Reassign...** picks another asset for that parameter only.
  **Reassign all uses...** picks once and replaces the path everywhere in the
  effect, child graphs and Spawnable Groups included. Each is one undo step.
  The assets recorded per engine follow when they recorded the old path
  (Unreal, Godot); Unity's own reference is replaced when you pick in Unity.
- An engine path is only checked while that engine is connected; until then it
  is not reported. Local files are checked on disk.
- **Export VFX** still writes the package and names the missing assets: the
  engine uses its fallback until they are reassigned. Export stops only where a
  package cannot hold the reference at all, and then also lists the missing
  assets.
- MCP: `libera_missing_assets` lists them with every use,
  `libera_missing_assets_reassign` reassigns one place or every use.

## Report a problem

Include the build number, engine version, reproduction steps, expected result and
first error. A small reproduction project is easier to inspect than a production
scene. Remove private paths and connection invitations before sharing logs.
