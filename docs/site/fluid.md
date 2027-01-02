---
title: Fluid
---

[Home](index.md) · [Local Field](local-field.md) · [World Fields](fields.md) · [Particles on the GPU](gpu-particles.md)

# Fluid

> **Audience:** Effect Artists & Designers — simulate smoke, ink, fire and water on a grid, and connect the flow to particles and Fields.

A fluid simulates a grid of cells on the GPU: smoke and ink swirling in a flow, fuel that burns, water with a surface. Pick a preset, adjust the source and forces, then preview it through a connected engine. The flow can carry GPU particles, be pushed by World Fields, and carry the particles of other effects.

There are two fluid nodes. They share the workflow below; the sections after it say what each one adds.

| Node | Simulates | Drawn as |
| --- | --- | --- |
| **Fluid 2D** | A plane of cells: smoke / ink, side-view water, top-down shallow water, fire | A plane, or the texture of another renderer |
| **Fluid 3D** | A box of cells: smoke / ink, fire, grid water | A volume, ray marched in the box |

Start with a small grid so you can tune the motion before increasing detail.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Add a fluid

1. Open the scope's [Local Field graph](local-field.md#open-the-local-field-graph). A fluid belongs to the scope that plays it: the effect root or a Spawnable Group. It cannot be placed in the Effect Graph.
2. Right-click empty space and choose **Add Node ▸ Fluid 2D** or **Add Node ▸ Fluid 3D**.
3. To place the fluid, add an **Owner Matrix** or a **Transform** in the same Local Field graph and wire it into the fluid's **Draw Matrix**. **Owner Matrix → Draw Matrix** moves the fluid with the object that plays the effect. Without one, the fluid sits at the world origin.
4. Double-click the fluid (or click its card on the [Local Field screen](local-field.md#the-local-field-screen)) to open its **Fluid Flow**. The Inspector shows the fluid's settings for as long as its Flow is open, wherever you click.
5. Pick the **Simulation model / preset**, then adjust the grid, domain, source and model settings.
6. Export the whole effect as `.lfxp` and play it in the engine. Compiling alone does not run the simulation.

A fluid never goes idle. When it is in the root's Local Field graph and the effect should keep playing, turn **End automatically when idle** off and end the effect yourself, with Finish (give it a time, a fluid is not waited for) or Stop. A Spawnable template needs a Spawn Signal and an appropriate **Life Time**.

## Fluid 2D

The Fluid Flow of a Fluid 2D shows five cards from top to bottom: **Grid and domain**, **Source**, **Forces**, **Outputs (Local Field)** and **Display**. Click a card (or **Show settings**) to jump to its settings in the Inspector.

[![Fluid Flow with Grid and domain, Source, Forces, Outputs and Display cards](images/editor/fluid-2d-flow-en.png)](images/editor/fluid-2d-flow-en.png)

[![The Fluid Flow in the editor, and in the Inspector the simulation model, the output plane and the grid](images/editor/fluid-2d-output-en.png)](images/editor/fluid-2d-output-en.png)

| Model | What it simulates | How it is drawn |
| --- | --- | --- |
| Smoke / ink | Smoke or dye carried by a swirling flow | A density plane |
| Side-view water | Water with a free surface in a closed box, seen from the side | Water tint, reflections, foam on the surface edge |
| Top-down shallow water | Water depth and flow on a flat bed, seen from above | A displaced water surface with reflections and foam |
| Fire (fuel / temperature) | Fuel that ignites, heats, cools and leaves smoke | Glow by temperature, plus smoke |

Changing model loads that preset's settings and clears its previous force nodes. Source coordinates are normalized; radius and depth use simulation-domain distance units. Leave **Output plane: Auto / On / Off** at Auto to use the dedicated renderer.

Free-surface water is a grid simulation: splashes are transported water fractions. It does not create detached droplet geometry or a particle liquid solver. The box is closed and no water gets lost, so a source that stays on fills the box after a while. The surface is drawn where a cell is half full. Water that fills no cell to the half, such as a thin film or a very small drop, is still there but is not drawn; the same is true for the water of a Fluid 3D. Use more cells to see finer water. Shallow water represents one depth per horizontal cell; it cannot represent overturning waves. Fire emission is visualization, distinct from fuel consumption and temperature evolution.

### In the engine

These small test grids (24 × 40 cells) show each model playing in Unity. They are not production scenes.

![Unity side-view water with an active source](images/editor/fluid-2d-unity-free-surface.png)
![Unity top-down shallow water with an active source](images/editor/fluid-2d-unity-shallow-water.png)
![Unity fuel and temperature combustion](images/editor/fluid-2d-unity-combustion.png)
![Unity smoke before simulation](images/editor/fluid-2d-unity-initial.png)
![Unity smoke after simulation](images/editor/fluid-2d-unity-risen.png)

### Draw the fluid with another renderer

A Fluid 2D publishes three outputs that other renderers can use:

| Output | Contains |
| --- | --- |
| `ColorOutput` | Display color and opacity, for ordinary Sprite textures. |
| `DyeOutput` | The same color with premultiplied alpha. |
| `FieldOutput` | Raw data: velocity, density (or water depth) and temperature. |

In the fluid's **Display** settings, choose a draw in the same scope, its texture input and an output, then bind it. A **Ribbon renderer** has no texture of its own: wire a Procedural Material to its Material pin and show the fluid on that. On a ribbon that runs to the right, read it at `1 - V`, or it is upside down ([UV](material-parameters.md#uv)). A material can also take `DyeOutput` or `FieldOutput` if it is made to read that data.

A **Procedural Material** takes the outputs, too: choose the material and one of its textures, *Texture 0* to *Texture 3*. See [Bend a picture with the flow](#bend-a-picture).

When a draw uses the fluid's color, the fluid's own plane is hidden automatically (set **Output plane** to On to keep it). Hiding the plane does not stop the simulation.

### Bend a picture with the flow {#bend-a-picture}

A Procedural Material can read how the air of a fluid moves, and bend its picture with it. The sample `FlameInWind` does this with a flame and its smoke.

1. Open the material and add a **Texture** node. It may read at any place, or at the whole sprite when **UV** has no wire.
2. In the fluid's **Display** settings, bind `FieldOutput` to that texture of the material.
3. Add a **Displace** node. Wire the picture to **Picture** and the Texture node to **Map**, and set **Read map as** to **Velocity (of a fluid)**.
4. Set **Strength**: how far the picture moves at 1 metre a second, in sprites. 0.1 moves it by a tenth of the sprite. Use **Mask** to hold a part in its place, such as the foot of a flame.

What a Texture node gives for each output:

| Output | Red, green, blue | Alpha |
| --- | --- | --- |
| `ColorOutput` | The color | The opacity |
| `DyeOutput` | The color times the opacity | The opacity |
| `FieldOutput` | Velocity along the width, velocity along the height, density | Temperature (0 where the model has none) |

* **The numbers of `FieldOutput` come as they are:** metres a second, with a sign and without a limit. Red above 0 flows to the right of the fluid, green above 0 flows up. 0 is still air.
* **The picture stands upright.** The top of the sprite is the top of the fluid, and its edge does not repeat. Use **Transform UV** when the sprite shows only a part of the fluid.
* **The bend goes along the axes of the picture, not of the world.** A flow to the right of the fluid moves the picture to the right of the sprite. For a sprite that faces the camera beside an upright fluid, this is the wind that you see when you look along +Z. Seen from behind, the sprite still turns its right to your right, so it leans against the wind. A sprite that is turned or mirrored, and an effect that is turned, take the bend with them. Turn the fluid with its **Draw Matrix** in the same way, or change the sign of **Strength**.
* **When the fluid is off** in a quality tier or Feature Level, a material that reads only `FieldOutput` stays and reads still air: a flame without wind is still a flame. A draw that reads `ColorOutput` or `DyeOutput` goes off with the fluid, because it has nothing to show. In the first moment, before the fluid has moved, the air is still and there is no color.
* Several materials can read one fluid. Each instance of a Spawnable Group reads its own. A fluid and its material belong to the same scope.
* A **Sprite Flipbook** node cannot read a fluid, and a texture takes either a Procedural Texture or one fluid. The export stops and names the material.
* Some graphics chips cannot smooth between the cells of `FieldOutput`. The bend then goes in small steps. A finer grid hides them. The same is true of Engine Materials.

### A fluid in toon style {#toon}

Four nodes in a Procedural Material give smoke in flat tones, for example ground smoke.

1. Add a **TextureSample**, a **Channel**, and [Toon Shading](procedural.md#toon-shading), and wire them in this order to the Image Result. Set **Channel** to 2 (blue): that is the density. It goes to **Density**.
2. Set Blend of the material to **Masked**.
3. In the fluid's **Display** settings, bind `FieldOutput` to that texture of the material.
4. Draw the material on a sprite. For smoke on the ground, lay the sprite down with the group **Flat on Ground**.

**Cut out below** decides how much of the thin smoke goes. A larger **Source amount** makes denser smoke; raise the cut until the thin smoke is gone. **Color** of the fluid has no effect here; the two colors of Toon Shading do.

The sample `FluidToonGround` shows all of it: a ring of smoke that a drain draws inwards, flat on the ground. Ask AI Chat to add it.

## Exposure compensation {#exposure-compensation}

In Unreal, and in Unity with URP, the fluid's own plane and volume get darker and brighter with the camera's exposure, like everything else in the scene. **Exposure compensation** takes that out again:

* **0** (default): follows the exposure, as a campfire does.
* **1**: looks the same at every exposure, as magic fire may. Values in between mix the two.

If new smoke looks too dark in a bright Unreal level, raise it. In Unity the exposure is **Post Exposure** of URP's Color Adjustments; the built-in pipeline has none, so the value makes no difference there. Godot draws fluids as an unlit material, which the camera's exposure setting does not change, so the value makes no difference there either. In Godot, automatic exposure (Forward+) still changes the fluid at any value.

## Fluid 3D

A Fluid 3D simulates a box of cells and draws it as a volume.

| Model | Simulation | Volume renderer |
| --- | --- | --- |
| Smoke / ink volume | Velocity projection with buoyancy and transported density | Absorbing smoke, lit from above |
| Fuel / temperature fire | Fuel injection, ignition-gated burning, heat release, cooling and smoke | Temperature emission over grey smoke |
| Grid water (fraction, free surface) | Water fraction on the grid with gravity; air cells hold zero pressure | Clear where it is thin, dark where it is deep; it mirrors a sky and shows foam where water rubs on water |

Changing model loads its preset at the current grid; force nodes are kept. Set the grid (8 to 256 cells per side; 64³ by default) and the domain box in metres. Start with a small grid such as 64³; larger grids such as 128³ exceed the per-scope GPU memory limit. The source has a normalized position in the box, a radius in metres, an amount and a velocity. Without a Draw Matrix the box spans `[0, size]` on each axis from the world origin (Y up).

Water is a grid simulation: it carries no drops smaller than a cell. For drops, right-click the fluid's card and choose **Add spray**; see [Spray of water](point-sets.md#spray-of-water). **Add foam** makes foam that lies on it; see [Foam of water](point-sets.md#foam-of-water). For top-down shallow water, a Fluid 2D is cheaper.

The box is closed on all sides, and the amount of water only grows while the source pours. A source that never stops fills the box. Set **Source stops after** to keep the level where you want it.

![Two fluids of water on a floor: a thin jet falls into a clear pool, and a thicker one throws up spray](images/fluid-3d-water.jpg)

The volume is drawn by ray marching the box. **Ray march steps** (8 to 512) trades quality for cost. The simulation runs in buffers; at the end of each frame its result is copied into two half-precision 3D textures (velocity and density; temperature, smoke and water fraction), and the ray march reads them with hardware trilinear filtering. GPU particles that read the fluid still read the simulation's buffer, so they match CPU particles.

![Fluid 3D architecture: 3D domain grid, forces, ray march volume, and Local/World Field outputs](images/diagrams/fluid-3d-architecture.png)

These samples are not files in `Assets/Samples`: ask AI Chat or an [MCP client](mcp-guide.md) to add one to the open document.

| Sample | Shows |
| --- | --- |
| Fluid3DSmoke | Rising smoke |
| Fluid3DFire | Burning fuel with temperature emission |
| Fluid3DWater | A jet that falls into a pool of grid water for 8 seconds, then the pool calms down |
| Fluid3DSpray | A jet that throws [spray](point-sets.md#spray-of-water) while it falls into a pool, for 6 seconds |
| Fluid3DSprayFoam | The same jet with spray and [foam](point-sets.md#foam-of-water): drops that fly, and patches that lie on the water |
| Fluid3DRockingTank | A closed tank whose water a [wind](#push-the-fluid-with-world-fields-wind) pushes to and fro; foam where the waves break |
| Fluid3DParticles | GPU particles carried by the volume velocity, glowing by density |
| Fluid3DThickSmoke | A dense puff of smoke, lit by the scene's main light, that ends by itself |
| Fluid3DCloud | A cloud [with the shape of a Field](#filled-by) that stands still, lit by the scene |
| Fluid3DExplosion | A burst of fire that lights its own smoke from inside, and ends by itself |
| Fluid3DWorldField | A Field pulls the smoke in; the smoke is published as `Libera.Smoke` and seeker particles follow it |

### Light and shadow {#light}

Smoke and fire can take the light of the scene: the side towards the light is bright, the other side lies in the shadow that the smoke casts on itself, and fire lights the smoke around it. **Light on the smoke** switches it on:

| Setting | What you see |
| --- | --- |
| Not lit | The smoke has the same light everywhere. It costs nothing extra |
| The scene's main light | The smoke follows the scene's main directional light, also while the light turns |
| Its own light | The smoke keeps the light that you set on the card, whatever the scene does |

**Shadow colour** is what is left where no light arrives: black for the darkest shadow, a dark blue for a soft one. **Shadow strength** makes the smoke more or less transparent for light. The start values are meant to look right without changes; the rest is folded away under **More about the light**.

The main light is the brightest directional light; Unity takes the **Sun Source** of its Lighting settings first. To use another one, name it on the player in the engine: **Scene Light** (Unreal: Libera Effect component, Unity and Godot: LiberaFxEffect). Where the renderer does not tell its light, the smoke uses the values of its own light and the log says so once. Water keeps its own look.

**Light Renderers light it too.** The lights of [Light Renderers](light-renderer.md) in the same scene, also those of other effects, light a fluid that is lit: the four that reach its box best. They cast no shadow in the smoke. A fire whose own light is on takes only the lights of other effects, as a Light Renderer in the same effect usually stands for the light of that fire. To light it with the Light Renderers of its own effect, set **Fire lights the smoke** to 0. To take no such lights, clear **Light Renderers light it too** under **More about the light**. Point lights that you place in the scene do not light the smoke.

What the engines tell about their light differs:

* **Unreal**: the light from all around (sky light) cannot be read, so the smoke uses its own **light from all around**, brighter when the main light is brighter.
* **Unity**: works with the built-in pipeline and URP. With another render pipeline the smoke uses its own light.
* **Godot**: the light of a sky cannot be read, so the smoke uses its own **light from all around**; an ambient color is read. With physical light units the smoke uses its own light.

**What it costs.** One whole frame of a scene with only the sample, in Godot (Forward+, 1280 × 720, Radeon RX 6700 XT). The fluid stood still for this, so its simulation is not in the times. The shadow is made again in each frame while the smoke moves or the light turns; that is the last column.

| | Not lit | Lit, nothing moves | Lit, shadow made in each frame |
| --- | --- | --- | --- |
| Fluid3DThickSmoke | 0.69 ms | 0.71 ms | 0.74 ms |
| Fluid3DExplosion | 0.69 ms | 0.74 ms | 0.81 ms |

**Source stops after** gives a fluid an end: after that many seconds no more smoke or fuel comes in, and what is there thins out. Put the fluid into a [Spawnable Group](groups.md#spawnable-groups) with a **Life Time** and the effect ends by itself, like the samples Fluid3DThickSmoke and Fluid3DExplosion.

### Things in the fluid {#things-in-the-fluid}

A solid object hides the part of a Fluid 3D behind it. An object that stands in the water shows through the water in front of it.

Water is drawn before everything transparent, and smoke and fire after it. So spray and foam lie on the water, not under it:

* A LIBERA particle, ribbon or model that is transparent fades by the depth of the water in front of it. This is true for every effect in the view, not only for the one that has the water. The first 3 cm of water do not count, so foam on the surface stays bright.
* An **Engine Material** from your own project does not fade. It is drawn over the water.
* A **GPU ribbon without a material** does not fade. Give it a Procedural Material.
* The [Draw Order](draw-order.md) card does not list the water, because it always comes first.
* When two waters lie one behind the other, particles fade by only one of them.
* **Godot**, Mobile renderer with MSAA: water is drawn last there, and nothing fades. Turn MSAA off, or use Forward+.
* **Unity**: works with the built-in pipeline and URP. Water asks the camera for its depth texture. Smoke and fire do not ask, and use it only when it is there. Turn on **Depth Texture** in the URP asset to let solid objects stop them inside the box.

A scene without water does no extra work for this.

## The source

The source of a Fluid 2D and of a Fluid 3D works in the same way. It pours smoke, fuel or water into a circle or a sphere. Turn **Sets the speed** on or off to say how that moves:

| Sets the speed | What happens inside the source | Use it for |
| --- | --- | --- |
| On | Everything moves at **Source velocity** (m/s), strongest in the middle | A jet, a chimney, a tap. 3 m/s to the right is X = 3, Y = 0, at any radius |
| Off | The source only pours. The flow around it carries that away | Smoke that rises by its heat alone, rain on a pond |

A speed of 0 with **Sets the speed** on holds the flow still inside the source. For water, **Maximum water speed** is the limit; the card tells you when the source is faster.

To push without setting a speed, turn **Sets the speed** off and add the force **Push at the source**. It is an acceleration (X, Y and, in 3D, Z times **Strength**, in m/s²) that acts only inside the source and only while the source is on. Set the speed for a calm foot or a jet; push for a ragged foot, as flames have it (the sample `FluidFire`).

### Other shapes of the source

These are for a Fluid 2D.

* **A ring**: set **Source ring radius** to more than 0. The source then pours along a ring of this size, and **Source radius** is how far it reaches to both sides of the line. Use it for dust around a landing or smoke around a magic circle.
* **The whole area**: make **Source radius** much larger than the domain and turn **Sets the speed** off. Every cell then gets almost the same amount.

<a id="filled-by"></a>

## The shape of a Field

**Filled by** on the card of a Fluid 3D takes one Field, by a wire or by its name, as [Pushed by](#push-the-fluid-with-world-fields-wind) does. The smoke then has the shape of that Field: a cloud, a mist over the ground, or smoke that begins as a word. Only the model **Smoke / ink volume** takes a shape.

1. Make an **SDF Field** with the shape you want. It is 1 inside the shape and falls to 0 over its **Radius**, which gives the smoke its soft edge.
2. Wire it to **Filled by**.
3. Set **Density inside the shape**. For a ragged edge, raise **Noise at the edge**; **Size of the noise** is in metres. The noise only takes smoke away, so the shape does not grow.

The smoke starts with this shape and then moves like any other. Turn **Enable source** off if it must only dissolve.

**Stands still** is for a cloud or a mist that does not move. Nothing is simulated: the smoke is made once, and again only when its shape or its place changes, so what is left is the cost of drawing it. The source, the forces and **Pushed by** do nothing then. If the shape comes from particles, it changes in every frame, and the smoke is made again in every frame.

A fluid cannot fill another one. Particles and Fields cannot read a smoke that stands still; let them read the Field that fills it. It needs as much memory as a smoke that moves.

<a id="drain"></a>

## The drain

A drain takes fluid away at one place of a Fluid 2D, and the flow runs there from all sides. Set **Drain strength** to more than 0; **Drain X**, **Drain Y** and **Drain radius** then say where it is and how large.

A ring as the source with a drain in its middle draws smoke inwards. Add a little **Curl Noise** to the forces so that the smoke does not run in straight lines. In water the drain lowers the level, and the water around it flows in.

The strength is per second: 1 takes the amount in the middle of the drain once in a second. The flow towards it gets faster with the strength and with the radius.

## Forces

### Cell forces

The cell-force editor supports up to eight ordered nodes, evaluated per cell: **Cell position**, **Simulation time**, **Noise** or **Curl Noise**, a **Density / water depth** or **Temperature** field, and math/mask nodes (Add, Multiply, Sine, Smoothstep). **Acceleration** pushes everywhere, **Push at the source** only inside [the source](#the-source); in a Fluid 3D both have X, Y and Z. Select **Input A** and **Input B** from earlier nodes. For noise they mean position and time; disconnected noise inputs use the cell position and simulation time.

Example: Cell position + Simulation time → Curl Noise; Curl Noise × Density → force. Noise has frequency, seed, octaves, roughness and animation speed. Its pattern is the same at every play; turn on **Another pattern at each play** to add the [seed of the effect](time-and-determinism.md#seeds) to its seed. Smoothstep uses X and Y as its lower and upper thresholds. Value nodes that nothing reads are added together as the force.

<a id="push-the-fluid-with-world-fields-wind"></a>

### Pushed by: a Field, or another fluid

**Pushed by** on the card of a fluid takes one Field. Its **Force** pushes every cell of the fluid, at the centre of the cell and in every step, for as long as the effect plays.

- **Wire it**: a Field or another fluid of the same Local Field graph goes to the pin.
- **Or choose its name**: without a wire, the card shows a list with the Fields that the fluid can see. These are the Fields of its own scope, of the scopes above it and of the World Field graph.
- **A wire counts before the name.** While a wire is there the name is not shown.

A name that the fluid cannot see is an error on its card, and the effect does not compile.

Ways to use it:

| You want | Put into **Pushed by** |
| --- | --- |
| Wind | A **Primitive Field** with **Push** set to **Wind** |
| The wind of other effects too | **Collect Libera Fields** in the World Field graph. It also holds the wind that an explosion leaves in the air (**Linger**). The `FluidSmoke` sample does this |
| Smoke that is drawn to a point | A **Primitive Field** with **Push** set to **Pull in** |
| Smoke that is drawn to particles or to a line | **Collect Libera Particles** or a **Derived Field**: their Force points to what they found |
| Smoke that is moved by other smoke | The other fluid. Its **Strength** says how much of its velocity becomes a push |
| Several of these | A **Composite Field** that adds them |

How strong the push is, you set on the Field: its **Strength**.

**Order.** A fluid moves after the fluids that push it, so it feels them in the same frame. Two fluids can push each other, and a fluid can push itself (choose its own name): then all fluids of that loop read the frame before, and their cards say so.

Export the whole effect, not the fluid alone, when a Field pushes it.

## Drive another GPU particle system

Try the ready-to-edit [Fluid 2D velocity and GPU particle sample](gpu-particles.md#gpu-fluid-velocity).

A fluid is a [Field](local-field.md) of its Local Field graph. A particle reads it by its name, like every other Field.

1. Put the fluid in a scope's Local Field graph and give it a name, for example `Smoke`. Put a **Particle** card (with **Runs on** set to **GPU**) in that scope or a scope below it.
2. In Spawn or Update of the **Particle** card, add a **World Field** node and pick the fluid and an output (wire **Position** to sample anywhere else).

| Output | Meaning |
| --- | --- |
| **Velocity** | The speed of the flow in m/s, along the axes of the effect. |
| **Density** | How much smoke, or how deep the water is. |
| **Temperature** | The heat of a fire or of smoke. |
| **Inside** | 1 where the fluid is, 0 outside its box. |

Outside its box a fluid gives 0. For another value there, use **Compare** (`Inside > 0`) and **Select** to choose between the fluid's velocity and a fallback vector. A particle can read as many fluids as it likes, 2D and 3D together.

To spawn particles only where there is smoke, compare the density at random positions in Spawn. The fluid runs before the particles in the same frame. For a fixed flow from a texture, use a [Flow Map Field](local-field.md#flow-map-field).

## Carry other effects (World Field)

Turn on the fluid node's **Write to World Field** and give it tags with **Tags**.

* A **Collect Libera Fluids** Field that takes those tags reads the fluid's velocity and density, so particles of any effect that add its **Force** to their Velocity ride the flow. GPU particles read it on the GPU, at most one frame late; for CPU particles it is read back, 2 to 3 frames late. See [Fluids as Fields](fields.md#fluids-as-fields) and the sample `FieldFluidCarry`.
* A Fluid 3D can also be seen by a **Collect Libera Particles** Field: one point per dense coarse cell. The coarse cell size is the node's **Field readback cell** (0.5 m by default), and the density cut-off is **World Field publish threshold (density)**. To collect the fluid in the same effect, turn off the collector's **Exclude this effect** (on by default). Points arrive a few frames late, without slowing the game down.

Inside the same effect no tag is needed: a fluid is a Field that can be wired like every other one. See [Fluids as Fields](fields.md#fluids-as-fields).

While Write to World Field is off, or no Field collects the fluid, this costs nothing.

## Write a fluid as pictures {#pictures}

A fluid can become a sheet of pictures that an ordinary sprite plays. The sprite costs almost nothing, and always shows the same motion.

1. Connect the editor of your engine. It draws the pictures, in a scene of its own.
2. Right-click the fluid's card and choose **Write pictures…**
3. Press **Write…** and choose the folder. You are asked each time. By itself you get 2 seconds as 64 pictures of 256 × 256 pixels, on one sheet of 2048 × 2048.
4. Press **Open in the sprite editor** to play the sheet on a sprite and to change its timing. See [Write a texture as pictures](procedural-resources.md#write-pictures): the steps are the same.

The engine draws this fluid alone, from the start of the effect. The files are PNG, and a small text file next to them (`.json`) holds the size, the speed and the brightness.

* **Brightness**: a fire can be brighter than a picture can hold. The dialog then gives a number to multiply the sprite's color by.
* **Start** skips the time in which the fluid fills its box. **Loop** blends the end into the start, for a fluid that keeps going.
* The direction of the [light](#light) is fixed in the pictures. With the scene's light, one sun from above is used.
* A **Spawnable Group** around the fluid plays once, from the start, whatever spawns it in the effect. So the explosion of the sample Fluid3DExplosion becomes one sheet.

## Memory and the first play

Each playing fluid owns its grids, about 144 bytes per cell: 9 MiB for a 256 × 256 Fluid 2D, 36 MiB for a 64³ Fluid 3D. To avoid a hitch the first time a large fluid plays, the game can create the grids while loading and reuse them; see [Preallocate fluid grids](engine-integration.md#preallocate-fluid-grids). The platform profile's `fluidMemoryMiB` caps fluid grid memory; a fluid that does not fit does not start, and the rest of the effect keeps playing.

**Maximum step** and **substeps** limit the work per frame. If a frame takes too long, the extra time is dropped (and reported) instead of piling up. Water takes longer steps first, so it keeps its speed at 30 frames per second with the settings of the presets. **Pressure iterations** affect smoke, water and fire. **Vorticity** adds swirl; 0 turns it off.

All fluids of the game together also have a limit, so that a slow graphics card always answers in time: otherwise the system would reset the card, and the game would end. When many large fluids play at once, or the game moves an effect on by many steps at once, some fluids wait for a picture and then run slower than the effect. The log says it once for each effect. Use smaller grids, fewer **Pressure iterations** or fewer **Maximum substeps** then.

## Solver steps (advanced)

**Solver steps (advanced)** at the bottom of a Fluid 2D's Flow is for advanced tuning; the model, source, force and grid settings cover normal smoke, fire and water effects. If you modify it, choose **Use built-in plan** to restore the default simulation.

## Limits

* The domain has closed walls. There are no authored solid obstacles or terrain bathymetry yet.
* Solid objects hide a Fluid 3D, but the flow does not go around them.
* Lighting and refraction for production water are not available yet.
* Up to 16 GPU programs per scope, fluids included.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
