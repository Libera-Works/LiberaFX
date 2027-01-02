---
title: Graph Groups, Spawnable Groups and Effect nodes
---

[Home](index.md) · [Graph fundamentals](authoring.md) · [Signals and lifecycle](signals-and-lifecycle.md)

# Graph Groups, Spawnable Groups and Effect nodes

A group is a node that holds a graph of its own. LIBERA FX has two kinds, and they do different jobs:

* A **Graph Group** tidies and reuses graph logic. Its contents run as part of the graph that holds it.
* A **Spawnable Group** is a template. Every **Spawn** creates a new running copy, an *instance*, with its own clock, lifetime and particles. Several instances can run at once.

An **Effect node** is a Spawnable Group whose contents come from another effect file: a finished effect played inside this one ([Effect nodes](#effect-nodes)).

This page shows how to build both, how values and Signals cross their boundary, and how to share Graph Groups between projects. The bundled samples [Fireworks](fireworks.md) and `ElementHits.lfxproj` use Spawnable Groups.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Which one do I need?

![Comparison of Graph Group (inline reusable logic) vs Spawnable Group (independent instances)](images/diagrams/groups-comparison.png)

| | Graph Group | Spawnable Group | Effect node |
| --- | --- | --- | --- |
| Runs | Inline, as part of its parent | Once per **Spawn**, as a separate instance | Like a Spawnable Group |
| Time | The parent's time | Its own: **Time** starts at 0 for each instance | Its own, like a Spawnable Group |
| Lifetime | None of its own | **Life Time**, then **Destroy (natural)** | Ends by itself when idle, as the effect does on its own, then **Destroy (natural)** |
| Pins | **Group Input** / **Group Output** nodes | **Spawn Input** / **Group Output** nodes, plus **Spawn**, **Then (immediate)**, **Destroy (natural)** | The other effect's Game I/O, plus **Matrix**, **Spawn**, **Then (immediate)**, **Destroy (natural)** |
| Contents | Edited here, or a linked library asset | Edited here | Another `.lfxproj`, referenced; edited in its own file, never copied here |
| Typical use | A reusable "wobble", a colour ramp, a matrix chain | A burst per hit, a firework shell, an impact that can overlap the previous one | A finished splash, an explosion S/M/L or a muzzle flash reused in this effect |

A [Code node](code-node.md) is a Graph Group that is written as text, for calculations.

Do not use a Graph Group to make copies of an effect at run time; only a Spawnable Group (or an Effect node) creates instances.

## Graph Groups

### Make one

* Select nodes and press **Group selected nodes** in the graph toolbar. Wires to the other nodes become pins: a value that the selection reads is one input, a value that the others read is one output, each with the name of its node or of its named reroute. If a frame is selected with its nodes, the group takes the name of the frame. The effect calculates the same as before, and one undo step brings the nodes back. A node that stands between the selected ones has to be selected too; the status line names it.
* Or right-click the canvas and choose **New Graph** for an empty Graph Group.

Double-click a group to open it and use the breadcrumbs to go back, or expand it in place with its expand button. The view then moves just far enough to show the opened group; the zoom stays.

### Give it pins

Inside the group, add **Group Input** and **Group Output** nodes. Each one becomes a pin on the group node. They must sit directly inside the Graph Group (particle stages use them too).

<a id="input-type"></a>
Each is one node for every type: Scalar, Int, Bool, Vector 2, Vector 3, Vector 4, Color, Matrix, Signal, or an enumeration such as a list of choices.

* **The first wire gives the type.** A node without a wire, inside and on the group's pin, takes the type of the first one you connect. After that, a wire of another type gets a conversion, as on every node.
* **You can choose it:** select the node and set **Type** in the Inspector. The name, the pin and every wire that fits stay. A wire that does not fit is removed, and the status line names it. The default value is converted: a number fills every component of a vector, and a vector keeps its first ones. One undo step brings everything back.

The **Spawn Input** and **Group Output** of a Spawnable Group and the **Particle Input** (CPU and GPU) and **Particle Output** (CPU only) of a **Particle** card work the same way, with the types they can carry.

To let the parent change a setting without opening the group, select a node inside, and in the Inspector use **Expose … on the parent group** on the parameter; curves are exposed with **Expose selected curve(s)**. **Configure exposed items** on the group chooses what the group shows.

#### What a pin gives without a wire

A **Group Input** has an input pin of its own, **Default**. Type a number under its "▸", or wire a node to it, such as **Time**. A pin of the group takes the first of these that there is:

1. the wire on the group's pin;
2. the number set on this use, if you exposed the Group Input's Value;
3. the wire on **Default** inside the group;
4. the number on the Group Input.

A pin that takes its value from a node inside shows it, for example `Speed = Time`. Reset the number on a use to get the node back.

#### Settings that choose

Expose a number or an Enum that chooses in a [**Select**](signals-and-lifecycle.md#select) or an **Enum Select** to offer variants of a group. As long as the choice is a fixed number, the exported effect contains only the chosen input, separately for each use, so further variants cost nothing at run time. An **Enum Select** stays a choice at run time when another branch also holds a group or feeds something else, such as a Signal; **Select** has no such limit.

#### Where a group can be used

The nodes inside decide it: a group that reads the **Age** of **Particle Stage Input** works in the Spawn and Update stages (CPU and GPU), one that reads **Nearby Particles** works in those stages on the CPU only, and a group of plain maths works nearly everywhere. The Node List offers a linked group only where it works, and a group in the wrong place names the node that does not fit.

In the Inspector, **Usable in** lists the places. Uncheck one to keep the group out of it, for example a helper meant for **Update** only. You can narrow the places, not add to them.

#### Groups in a picture {#groups-in-a-picture}

The graph of a Procedural Texture or Procedural Material takes Graph Groups too, with two differences:

* Every value in a picture has four channels, so wires of different widths fit. A pin for one number takes the first channel, and one number fills all four.
* A picture with a group opens as **Nodes** only. The **Stack** has no card for a group.

At export the nodes of the group take its place, so a group costs exactly what its nodes cost.

### Reuse it in other effects

1. Choose a **Group library directory** in **Edit → Settings → Project → Projects and Folders** and save the profile.
2. Select the Graph Group and, in the Inspector's **Group asset** row, press **Save group to the active project library** (the save icon). The group is now a linked asset with a version number.
3. Add it to other effects from the Node List.

* The padlock locks or unlocks the asset. A locked asset cannot be edited or saved over; values exposed on each use can still be changed.
* **Make Unique** detaches one use from the asset, so later edits change only that node.
* When the library has newer versions, the window **Group updates available** lists them when the project is opened. **Update all without conflicts** updates the listed uses in one step that can be undone:
  * The values and curves you set on a use stay, and so do the wires to pins that are still there.
  * A use is kept as it is when its inside was changed locally, or when the new version has no place for one of its values any more (the setting is gone, has another type or no longer allows the value). The window names those values.
  * Until you take the update, the converter and the transfer to a game refuse a use that has its own values and an older version. A use without own values takes the newest version by itself.
  * If you chose **Keep current versions**, open the project again to get the window back.
* Bundled standard modules (motion, forces, emitters, **Start / Loop / End** and others; see [Standard Group Modules](node-reference.md#standard-group-modules)) are read-only. Their settings (and curves such as Alpha Curve) are exposed, so each placed module sets them in the Inspector without cloning. Use **Clone to Project Library** to make an editable copy.

## Spawnable Groups

### Make one and spawn it

1. Right-click the canvas and choose **New Spawnable Group**.
2. Connect a Signal to its **Spawn** pin, for example from **On Start**, an **Input Signal** from the game, or a **Delay**. Every event that arrives creates one new instance.
3. Double-click the group to edit what each instance contains: particles, Direct Draws, nested Spawnable Groups, its own **On Start**, and so on.
4. Add a **Life Time** directly inside to give each instance a lifetime. Without one, an instance runs until something ends it ([How an effect ends](signals-and-lifecycle.md#how-an-effect-ends)).

The group's outer pins:

* **Then (immediate)** fires in the parent as soon as an instance is spawned.
* **Destroy (natural)** fires when an instance has ended naturally: its Life Time has passed, its particles have finished and its waiting Delays have run. It does not fire when the effect is stopped or forced to end.

Inside an instance, **Time** and **Instance Age** start at 0, randomness gets the instance's own seed, and particles belong to that instance only. **Owner Matrix** still reads the object that plays the effect. A Spawnable Group can contain other Spawnable Groups, up to 12 levels deep; an instance sees its own and its parents' [Local Fields](local-field.md), never a sibling's. A tagged Point Set belongs to the effect, not to an instance: other effects collect its points once, however many instances play.

### Send values in: Spawn Input

Add a **Spawn Input** node inside the group. The group gets a pin of its [type](#input-type), which can be a Bool, Color, Scalar, Matrix, Signal or vector. Set its **Binding mode**:

* **Capture at spawn**: the value is read once, when the instance is created, and stays fixed. Use it for "where this burst was fired" or "how charged the shot was".
* **Live**: the value is read again from the parent before every update, so the instance follows changes.

When the pin is not connected, the node's **Default** is used. **Life Time** is always read once, at the start, even if its seconds come from a Live input.

**Spawn Input (Signal)** adds a Signal pin. An event on it is sent to *every* instance that is running at that moment. Spawn still creates a new instance.

### Pause a group: Paused

Every Spawnable Group and every Effect node has a **Paused** pin (Bool). While it is on, the instances of the group stand still, as an effect does that the game pauses: nothing in them moves, nothing is born, and what was drawn stays drawn. Use it to save time for a part that has finished its movement and only stands there, or to hold a part until something happens.

* Connect a Bool: an **Input Property** of the game, or a comparison, for example **Time** > 2. When the pin is not connected, nothing is paused and nothing is paid for it.
* The whole time of an instance stands still: **Instance Age**, **Effect Age**, **Life Time**, **Delay**, particles, Fields and the groups inside. After the pause everything goes on where it was. No particles are made up for the time of the pause.
* What was drawn stays as it was, also when the camera moves: a sprite that turns to the camera may keep its direction until the pause is over.
* A paused instance does not follow its owner or its **Matrix**. After the pause it goes to its new place at once.
* The value comes from the parent. What stands still cannot end its own pause.
* An instance that starts while **Paused** is on starts, and then stands still.
* A Signal to a paused instance is heard at once, but its particles are born after the pause.
* A paused instance is not idle: an effect with **End automatically when idle** waits for it. When the parent ends, **Paused** no longer holds, and the group plays to its end.

### Where an instance is: Instance Matrix

Every Spawnable Group has an **Instance Matrix** pin. It says where each instance is: the engines measure the instance's level of detail distance from it, sort its renderers at it and centre its bounds there ([Quality and LOD](quality-lod.md), [Draw order](draw-order.md)). It moves nothing by itself.

* Wire **Owner Matrix** for an instance that stays with the owner, a **Transform** of a captured position (a hit's world position) for one that starts elsewhere, or the **Group Output (Matrix)** of the sibling whose **Destroy (natural)** spawns it.
* Left unconnected, the pin is identity: the effect's world origin. It is never the owner implicitly.
* Inside the group, an **Instance Matrix** node reads the same matrix. Wire it into the Emitter or Draw Matrix of what the instance draws, so the drawing and the anchor agree.
* The group's **Instance Matrix binding** is **Capture at spawn** (the default) or **Live**, like a Spawn Input.

The effect's root always measures from the effect's owner. An **Effect node** uses its **Matrix** pin as its Instance Matrix.

### Send events and values out

* **Group Output (Signal)** inside the group adds a Signal output to the group. It fires in the parent once for each instance that reaches it. Use it to tell the parent (or, through an Output Signal, the game) that something happened in an instance.
* **Group Output** value nodes (Bool, Color, Scalar, Vector2, Vector3, Vector4, Matrix) can be wired to an **Output Property** or an **Output Signal**'s Value in the parent ([Game I/O](game-io.md#inside-a-spawnable-group)). Any other node in the parent cannot read them, except a sibling Spawnable Group that is started by this group's **Destroy (natural)**, through a **Capture at spawn** input. The value is the one the ending instance had. A **Group Output (Matrix)** can also feed that sibling's **Instance Matrix** pin, so the next instance is anchored where this one ended.

`Fireworks.lfxproj` shows the second case. **Launch** rises for 1.2 seconds and has a **Group Output (Matrix)** named *Burst centre*: a Transform 9.5 m above the Owner Matrix, where the shell ends. Its **Destroy (natural)** spawns **Burst**, and *Burst centre* feeds Burst's **Instance Matrix** pin. Inside Burst, an **Instance Matrix** node goes to the **Emitter Matrix** of the flash and the stars, so the explosion starts where the shell ended and its level of detail, draw order and bounds are measured there too.

**Destroy (natural)** can only start sibling Spawnable Groups (in the same graph): directly, through a **Sequence**, or through one **Delay**. Any other target is a compile error.

### Talk to the game

Game I/O nodes and **Current Camera** work inside a Spawnable Group as at the root: inputs reach every running instance, and outputs come from the instances ([Inside a Spawnable Group](game-io.md#inside-a-spawnable-group)). To address **one** instance from the game use the **Instance Game I/O** nodes ([Game I/O](game-io.md#talk-to-one-spawned-instance)).

## Effect nodes

An Effect node plays another effect file inside this one, so a finished, general-purpose effect (a splash, an explosion in three sizes) can be part of this effect instead of something the game has to play alongside it.

### Add one

* Drag a `.lfxproj` from the file explorer onto the canvas.
* Or open **Add Node ▸ Effects** (right-click the canvas, or the Node List). It lists the effects in this project's folder and its subfolders. Save the project first.
* Or use the MCP tool `libera_effect_node_add`.

The node is named after the file. Connect a Signal to **Spawn**, as for a Spawnable Group: every event starts one instance of the other effect.

### Its pins

* **Spawn**, **Then (immediate)** and **Destroy (natural)** work as on a Spawnable Group. **Destroy (natural)** fires when the instance has ended by itself. If the other effect has **End automatically when idle** on, it ends at the same moment as when the game plays it: nothing is left to emit, no particles are left (GPU particles count with their longest lifetime), and no Delay waits. An effect that never ends by itself, such as a fluid, plays until this effect ends.
* Each of the other effect's **Input Property** nodes becomes an input pin of the same type and name. It is read live, as the game would set it. **Input Signal** nodes become Signal inputs, sent to every running instance.
* Each **Output Property** and **Output Signal** becomes an output pin.
* **Matrix** places the effect. The other effect's **Owner Matrix** reads it. Left unconnected, the effect plays where this effect's owner is.

### The file stays the effect

An Effect node is a reference: this project saves the file's path, its asset id and the values you wire into its pins, nothing of its content. The other effect belongs to its own file; how this effect is played (its fixed step, Render View and quality) belongs to this project.

* The content is read from the file when this project opens, and again whenever you come back to this tab or save the other effect in another tab. Wires keep their pins by Game I/O name; a pin the file no longer has loses its wires, with a note in the log. The Inspector's **Effect** card shows the file, its revision and whether it is current; **Update** reads it now.
* **Open** (or double-click the node) opens the other effect in its own tab. Its content cannot be edited here.
* **Make Unique** copies the other effect's content into this project as an ordinary Spawnable Group that you can edit here; it no longer references the file. Shapes that its particles emit from go to this project's Attribute Graph. An effect with other Attribute nodes or a Topology Graph cannot be made unique.
* If the file moved, it is found again by its asset id in this project's folder and its subfolders, and the path is fixed.
* If the file cannot be found, the node keeps its pins and wires and shows a red frame, and the effect cannot be previewed or exported (the error names the node and the file) until the file is back or the node is removed.
* Saving this project to another folder keeps the paths pointing at the same files.
* The converter command line (`convert`) reads the files of Effect nodes the same way when it compiles; a missing file is an error there too.

### Limits

* An effect cannot contain itself, directly or through another effect's Effect nodes; adding or updating one that would is refused. Effect nodes nest at most 4 deep.
* The other effect's Fields stay where the effect was placed when it started. They do not follow a later change of **Matrix**, as the Fields of an effect played alone stay where its owner was. See [Fields and Effect nodes](fields.md#effect-nodes).
* The other effect plays as if the game had played it alone where the node's **Matrix** is at the start: birth positions, shapes and Fields all count from there. What reads its owner's matrix goes on following **Matrix**.
* **Effect Age** in the other effect counts from the start of the effect that the game plays, so it is not 0 when the node starts later. For what begins with the other effect, use **Instance Age** (or **Time**) in its file. **Graph problems** names an Effect node whose effect reads Effect Age.
* An effect that reads **External Points** or **Shared Points** is the exception. These points are places in the game's world, so the effect counts from the origin of the effect around it, and only what reads its owner's matrix follows the node.
* The [post process values](engine-integration.md#post-process-values) of the other effect become pins of the node, like its other Output Properties. Connect them to Output Properties of this effect to change the screen.
* An effect with a Field, Topology or Attribute graph cannot be made unique, because an ordinary Spawnable Group cannot hold those graphs.
* To pause the other effect alone, use the node's [**Paused** pin](#pause-a-group-paused). When the game pauses this effect, both stand still.
* **Owner Discontinuity** in the other effect tells of a jump of this effect's owner, also when **Matrix** is wired.
* Effect nodes that play the same file at the same revision store its programs once in the package. Each one is still its own instance, with its own inputs and Matrix. An Effect node you Make Unique stores its own copy ([Limits and costs](limits-and-costs.md#effect-nodes)).
* The other effect's engine assets (models, materials, textures) come with it when this effect is exported.

## Rules and limits

* Group Input and Group Output nodes belong directly inside a Graph Group (or a particle stage). Spawn Input, Group Output (Spawnable), **On Start**, **Life Time**, **Owner Destroy (request)** and Instance Game I/O belong directly inside a Spawnable Group; inside a Graph Group nested in it they are rejected.
* At most one **Life Time**, one **On Start** and one **Owner Destroy (request)** per Spawnable Group; the effect root takes one Life Time and one On Start too. Life Time seconds must be 0 or more.
* A **Live** input cannot read another Spawnable Group's output; use **Capture at spawn** on a Destroy route.
* The editor's Signal **Send** button does not work inside a Spawnable Group; use Preview Signal keys there.
* Graph hierarchy is limited to 12 levels.
* Spawnable Groups play in the engine through `.lfxp` packages; see [Particles inside Spawnables](cpu-particles.md#spawnable-ownership) and [Prepare playback](engine-integration.md#prepared-playback) for engine-side capacity settings.

## Next steps

* [Signals and lifecycle](signals-and-lifecycle.md): Delay, Sequence and how instances end.
* [Game I/O](game-io.md): drive spawning from the game.
* [Place the effect in the world](authoring.md#world-placement): Owner Matrix and Spawn Input (Matrix).
