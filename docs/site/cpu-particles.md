---
layout: bilingual
title: Particles
lang: en
---

# Particles

> **Audience:** Effect Artists & Designers — author particle emission, motion, and look on the CPU or the GPU with one **Particle** card.

Use the **Particle** card to give each particle an initial position, motion, lifetime and look with graph nodes. Its first Inspector setting, **Runs on**, selects **CPU** (the default) or **GPU**: switching changes only that setting and keeps every graph, wire and renderer ([Particles on the GPU](gpu-particles.md)). The canvas add menu has **New CPU Particle** and **New GPU Particle**; both add this same card. Double-click it to open its Flow and work down the cards: **Emission → Spawn → Update → Connect → Renderers**.

For a guided example, start with [Make a fountain](first-fountain.md). This page explains each stage and the settings you can change.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Follow the editor views

These are editor captures of a **Particle** card with **Runs on** set to **CPU**. Open an image at full size to read the pins and Inspector fields.

### 1. Parent graph: place the particle

Select **Particle** to set **Runs on** (**CPU** or **GPU**), **Particle capacity**, **Seed**, **Signal queue size** (Signals into the particles in one step when running on CPU) and **Write to World Field** in the Inspector. Its pins take an **Emitter Matrix** (where the emitter is) and a **Draw Matrix** (where the particles are drawn). Both are the world origin when unconnected; wire **Owner Matrix → Emitter Matrix** to emit from the object that plays the effect (see [Place the effect in the world](authoring.md#world-placement)). How many particles are born is set in the Emission stage, not here.

[![Parent graph with a Particle card and its Inspector](images/editor/cpu-particles-root-en.png)](images/editor/cpu-particles-root-en.png)

### 2. Inside Particle: the Flow

Double-click the particle to open its Flow. Each card opens the graph or settings for one stage. The order of the stages is fixed; inside each stage you wire nodes freely. **Connect** is empty at first: **+ Add** puts [Topology and Constraint cards](constraints.md#connect) into it, in the order you choose.

[![CPU Particle Flow with the stages Emission, Spawn, Update and Connect, and the renderer under Target: Framebuffer](images/editor/cpu-particles-stages-en.png)](images/editor/cpu-particles-stages-en.png)

### 3. Spawn: set initial values once

Spawn runs once when each particle is born. A new particle starts at the emitter position, moves up at `(0, 2.5, 0)`, lives 1.5 seconds and is 0.16 × 0.16 in size. Change these values, or replace them with shapes and random values, and connect the results to **Particle Stage Output**.

[![Spawn graph with Particle Stage Output selected](images/editor/cpu-particles-spawn-en.png)](images/editor/cpu-particles-spawn-en.png)

### 4. Update: move each living particle

Update runs for every living particle on every simulation step. The default graph uses **Integrate Motion** with gravity (`-9.81` on Y). Add **Gravity Force**, **Drag**, **Vortex Force**, **Noise Force** or **Radial Velocity** before **Integrate Motion** to shape the motion without writing math by hand.

**Noise Force** pushes the velocity along curl noise that flows over time, so particles swirl without piling up. Set **Strength** (curl noise has a typical length of about 0.5, so the typical push is about half of Strength, in m/s²), **Frequency** (how many swirls per metre), **Flow Speed** (how fast the pattern moves), **Octaves** (1–8, more fine detail) and **Seed**. For your own noise, the **Noise** group has **Gradient Noise** (-1 to 1), **Fbm** (-1 to 1), **Turbulence** (0 to 1) and **Curl Noise** (a vector) with Position, Seed, Octaves and Gain inputs. They use the same formulas and numbers on the CPU and the GPU, so a particle at the same position gets the same value. The **ReferenceFire** and **ReferenceSmoke** samples use Curl Noise in Update.

[![Update graph with Integrate Motion and its Inspector](images/editor/cpu-particles-update-en.png)](images/editor/cpu-particles-update-en.png)

<a id="5-renderers-choose-how-particles-look"></a>
### 5. Renderers: choose how particles look

The renderer cards come last. Choose **+ Add Renderer** to add another. Right-click a card for **Move Up**, **Move Down** and **Remove**:

| Renderer | Draws |
|---|---|
| **Sprite Renderer** | A quad per particle, drawn with the material on its Material pin (an Engine Material or a Procedural Material; with none, a plain square in the particle's colour, blended as alpha). The material decides how the sprite blends: for a glow, wire a Procedural Material with **Additive** blending. Set **Draw scale** and **Frame blending** in the Inspector. To soften a sprite where it meets the scene or nears the camera, use **Depth Fade** and **Camera Fade** in its Procedural Material ([soft particles](procedural-resources.md#soft-particles)). With an animation from the [Sprite editor](sprite-animation.md), the material plays it. |
| **Model Renderer** | A model per particle. Wire an Engine Model or a Procedural Model to its Model pin. A material on its Material pin replaces the model's own materials. |
| **Metaball Renderer** | Surfaces live particles as a fused 3D Marching Cubes mesh with blended vertex colors. Set **Iso Level**, **Voxel Size** and **Max Grid Resolution** in the Inspector, and optionally wire a material to its Material pin. |
| **Decal Renderer** | Projects one decal per live particle onto the ground and walls in its box (scorch marks, footprints). Set **Max angle** in the Inspector and wire an Engine Material made for the engine's decals; see [Decal renderer](decal-renderer.md). |
| **Light Renderer** | Lets each live particle light the scene around it, without shadows. Set Position, Color, Brightness and Radius in its Render Graph; it takes no material. See [Light renderer](light-renderer.md). |
| **Radial Blur Renderer** | Smears the view outward from each live particle, as far as its Reach. Set Strength, Reach, Length and more in its Render Graph; it takes no material. See [Radial Blur](draw.md#radial-blur). |
| **Ribbon Renderer** | A ribbon along one of the particle's ◆ topologies, drawn with the material on its Material pin (an Engine Material or a Procedural Material; with none, a built-in vertex-coloured ribbon). See [Draw particles as a ribbon](#draw-particles-as-a-ribbon). |

Every card takes its material (and a Model card its model) through pins on the **Particle** card, named *card name: Material* and *card name: Model*. Each pin takes either kind: an Engine Material or a Procedural Material, an Engine Model or a Procedural Model. Both kinds of material go on both kinds of model. A Procedural Material draws every slot of an Engine Model, in place of the model's own materials; a Procedural Model has one slot, 0 (a Decal card takes only an Engine Material made for decals). A card has no texture pin or texture setting: a texture reaches it only through its material. With a Procedural Material on a card, the card's Inspector shows **Particle values → Material**, which feeds particle attributes to the material's **ParticleParam** inputs (not on Metaball cards).

**Edit Graph** on a Sprite, Model or Metaball card opens its [Render Graph](render-graph.md), which places each particle for the camera or surface: the default Sprite graph faces the camera, the default Model graph follows the Draw Matrix. The Render Graph color reaches the material as per-instance custom data (or blended vertex colors for Metaball), so a material that reads it can tint each particle.

Renderer cards sit under **Target** cards. **Target: Framebuffer** comes first and draws to the screen; a new particle starts with it, and you can remove it like any target (with no targets the particle draws nothing). **+ Add Target** puts renderers under a Render Texture slot such as **Distortion**, where they write their material's RGBA for a post-process (heat haze, shock waves). Each Target card has its own **+ Add Renderer** that offers only the renderers it can take. See [Render Target](render-targets.md).

[![Sprite renderer selected in the CPU Flow](images/editor/cpu-particles-draw-en.png)](images/editor/cpu-particles-draw-en.png)

The engine draws all particles of a renderer together. It does not create one scene object per particle.

<a id="emission-host-graph"></a>

## Emission: how many particles are born

The **Emission** card opens a graph shared by CPU and GPU particles. A new particle has:

- **Emitter Rate**: particles per second. Fractions carry over, so 2.5 per second emits 5 particles every 2 seconds. **Duration (s)** ends it that long after the effect or its Spawnable Group started; 0 has no end.
- **Initial Burst**: a **Burst** that fires once from **Emission Start** when the emitter starts.
- **Spawn requests**: the output that tells the particle how many to create.

Emission is the only place that sets how many particles are born, for CPU and GPU particles alike. A particle built by a script or tool without an Emission graph gets the default one when the effect is opened or exported, filled in from the particle's stored rate and initial burst, so the engines play what the editor shows.

Other nodes for this graph:

- **Burst**: adds its **Count** each time it receives a Signal. See [Several bursts from one Signal](#burst-times).
- **Emitter Context**: the emitter's current and previous transform and time, for example to emit along the path of a moving emitter.
- **Previous Value**: remembers a value from the previous simulation step.
- **Group Input**: a Group Input placed here becomes an input pin on the **Particle** card. Use a Group Input Signal and a **Burst** to fire bursts from the parent graph.

### Several bursts from one Signal {#burst-times}

A **Burst** card has three numbers for its times:

| Number | Meaning |
| --- | --- |
| **Delay (s)** | How long the first burst waits after the Signal. |
| **Repeats** | How many bursts one Signal gives, from 1 to 1000. |
| **Interval (s)** | The time from one burst to the next. |

For a gun that fires three times, set Count 1, Repeats 3 and Interval 0.08. A new Signal starts a new row of bursts, and the earlier row goes on.

- The number of particles is the same at every frame rate, over a pause and with a fixed step. In a long frame a burst is born at the next moment that the effect calculates: the next burst, or the end of the frame. So its particles can be younger than the burst's own time says, by less than one frame.
- An effect that ends by itself waits for the last burst, and for the Duration of an Emitter Rate.

<a id="births-along-the-way"></a>

### Births along the way of a moving emitter

A fast sword or projectile moves far in one frame. Particles of an **Emitter Rate** are born one after the other along that way, so the trail is even at every frame rate. Each particle gets the place and the direction that the **Emitter Matrix** had when it was born, and it has moved and aged since then.

* An emitter that **stands still** spreads its births over the time of the frame, as soon as two or more fall in one frame. Without this, all particles of a long frame would appear at once and end at once. Their place is the same; only their age differs.
* A **Burst** belongs to one moment: its particles stay together.
* Nothing is spread in the first step, in the first one after a stop (**When off: Stop**, or the budget), and in a frame in which the owner teleports. Births of that frame get no velocity from **Inherit Velocity** either.
* Nor is anything spread over the way that the owner went while the effect stood still (a pause, a time scale of 0, frames of 0 seconds). <a id="births-after-an-engine-pause"></a>When the whole engine is paused and the effect gets no frame at all, LIBERA FX cannot see the pause. If your game moves the owner meanwhile, pause the effect itself too and resume it afterwards, or report the move as an [Owner Discontinuity](game-io.md#owner-discontinuity-cuts-switches-teleports).
* The births follow the **Emitter Matrix** pin. When it is not connected, or Spawn does not use it, the emitter counts as standing still.
* The place goes straight from frame to frame and the rotation turns evenly. When a graph moves the matrix with a jump (a curve that starts over, for example), the births lie on the way of that jump.
* The youngest particle lies up to one birth (1 / Rate seconds) behind the emitter. A ribbon drawn through the births ends there. When it must reach the blade, use a high Rate, or one birth a frame with the setting off, as the sample **SwordTrail** does.
* A ribbon through spread births has corners when the emitter turns fast, because the way between two frames is straight. For a round trail, take one birth a frame with the setting off, and an **Interpolate** node in the Topology Graph.
* When the **Particle capacity** is full, the last births of a frame are dropped, so the trail ends behind the emitter. Raise the capacity.

To switch it off, select the **Particle** card and clear **Spread births** in the Inspector. All births of a frame are then at the place where the emitter is at its end, and all have the same age.

<a id="continuous-or-burst"></a>

### Continuous, one-shot or on a Signal

The bundled samples set emission in one of three ways, always inside the Emission graph:

| You want | Set in Emission | Sample |
| --- | --- | --- |
| A steady stream | **Emitter Rate** above 0; leave the **Initial Burst** Count at 0. | `CpuFountain` (300 per second) |
| One burst when the particle starts | **Emission Start → Then → Emit** of **Initial Burst** with the Count you want; **Emitter Rate** 0. | `CpuRadial` (256 at once) |
| A burst each time something happens | Add a **Group Input (Signal)** and a **Burst** (with its own Count) and connect them. The particle gets a pin; wire a Signal from the parent graph to it (**On Start**, **Delay**, **Input Signal**, **Compare** with Event…). | `CameraSnowFollow` (a far jump of the owner refills the snow) |

A burst at the start of the particle belongs in **Initial Burst**, not in an **On Start** of the Effect Graph wired to a Burst pin. Use the Effect Graph's **On Start → Then** to start and order larger parts, such as Spawnable Groups (see [Fireworks](fireworks.md)).

A particle whose Emission graph is only Emitter Rate and Initial Burst knows when it has nothing left to emit: with **Emitter Rate** 0, or with a **Duration**, the effect can [end by itself](signals-and-lifecycle.md#how-an-effect-ends) once the particles have died. Any other Emission graph, for example one with a Burst pin, counts as able to emit again, so an effect root that holds it does not end by itself. Put such a particle in a Spawnable Group with a **Life Time**, or end the effect from the game.

### Particles that are already there at the start (Warmup) {#warmup}

A particle system starts empty: with a rate of 30 a second and a life of 2 s, the full 60 particles are there only after 2 seconds. To start with all of them, set **Effect Warmup** in the Inspector of the root (click empty space there). **Warmup time (s)** is how many seconds of the effect are computed before its first picture. A good value is the longest **Life** in the effect; more changes nothing for a steady stream, and it costs time at the start.

The warmup belongs to the whole effect. A particle has none of its own, fluids do not take part, and an effect that is lit or thrown in front of the player needs none. See [Effect Warmup](time-and-determinism.md#effect-warmup).

## Shape the emission

Use these nodes in Spawn and Update:

* **Emit from Shape**: a random place inside, on the surface or on the edge of a shape of the Attribute Graph, with an outward **Normal** for radial velocity or orientation. **New: Sphere**, **New: Box** and **New: Circle** make the shape in one step. A new circle lies on the ground; its **Facing** turns it. See [Emit from Shape](point-sets.md#emit-from-shape).
* **Random In Sphere**: a random direction and length without a shape, for a velocity that spreads to every side. Multiply it by the speed.
* **Emitter Input**: the **Emitter Matrix**, **Delta Matrix**, **Effect Time**, **Seed**, **Rate** and **Capacity**.
* **Point Set Sample** and **Read Point Attributes**: points on a **Procedural Model** named in the Attribute Graph. See [Emit from a procedural mesh](#emit-from-a-procedural-mesh-point-sets).
* **Standard modules**: **Normalize Age**, **Drag**, **Gravity Force**, **Vortex Force**, **Noise Force**, **Radial Velocity** and **Follow Emitter**, used with **Integrate Motion**; **Sphere / Box / Torus / Cone Location** and **Mesh Shell** for start positions in Spawn; and the usual module stack (Initialize Particle, Add Velocity, Size / Color over Life and more), see [Standard modules](#standard-modules).

Each particle has its own **Seed**, made from the **Particle** card's **Seed** and the particle's ID, so the same graph and seed give the same result each time it plays. A Random node placed in Spawn or Update needs no wiring: an unconnected Seed is the particle's Seed, and each node gets its own Sample Index (see [seeded random nodes](quaternion-random.md#unconnected-seed)). Connect a constant to Seed when every particle should get the same value. A particle on the GPU born in the same order with the same Seed draws the same random numbers (see [random numbers on the GPU](gpu-particles.md#random)). Each instance of the effect also mixes its own instance seed into the Seed, so placed and spawned copies vary; the same instance seed repeats ([looks that repeat, looks that vary](time-and-determinism.md#seeds)). A Random node's **Node Seed** gives it its own sequence (see [Node Seed](quaternion-random.md#node-seed)).

To make particles follow a moving emitter, connect a transform to **Particle → Emitter Matrix** and use the **Follow Emitter** module in Update (or connect **Emitter Input → Delta Matrix** yourself). On the first step, on the first one after a stop (**When off: Stop**, or the budget), or with no Emitter Matrix, nothing moves. When the emitter goes elsewhere while the effect is frozen, the particles follow it in the first step after that, but **Inherit Velocity** gives new particles none of that way. With a fixed step, when a long frame leaves time out (**Max steps per frame**), it gives them the speed that the emitter really had. In its first Update a new particle gets only what the emitter moved since that particle was born, which is nothing for a Burst.

Inside Spawn and Update:

* Readers such as Position give the value at the start of the stage, not a value written earlier in the same stage.
* **Age** on **Particle Stage Input** is the particle's own age in seconds. **Time** is the time of the effect (or of the Spawnable instance) and the same for every particle; an F-Curve without a wire follows it. See [Time](signals-and-lifecycle.md#time).
* **Step Delta** on the same card is the simulation step time (zero at birth). **Frame Delta** is the game frame time.
* A particle is removed when its age reaches its life, unless it [stays](#stay).

<a id="stay"></a>

### Particles that stay

For lights, letters or a shield that should open and then stand, select the **Particle** card and set **When life ends** to **Stay until the effect ends** in the Inspector. Give the particle the life of its opening, for example 2 seconds, and shape that with Age and the over Life modules as always. You do not need a life of a million seconds.

* **Age stops at (× Lifetime)** says where. With 1, the default, the particle keeps the look of the end of its life. Age stops here; use Time for a movement that never ends.
* With a smaller value, such as 0.7, the rest of the life is the farewell: when the effect ends, the age goes on from there and the particle disappears at the end of its life. With 1 nothing is left, so it disappears at once.
* "The effect ends" means **Finish**, a **Life Time** or the end of the Spawnable instance that the particle is in. **Stop** removes everything at once. GPU particles in a Spawnable Group disappear with their instance.
* While particles stay, **End automatically when idle** does not end the effect.

<a id="standard-modules"></a>

### Sway of its own, and one wind for all {#sway-and-wind}

Snow, petals, dust and embers need two movements. Each particle sways at its own pace, and one wind blows through all of them.

**The sway** is one [Code](code-node.md) node in **Update**:

```text
Amount : input Scalar = 0.45
own   = particle.read()
aside = own.age * randomScalar(sampleIndex: 11, min: 1.1, max: 2.4) + randomScalar(sampleIndex: 12, max: 6.283)
front = own.age * randomScalar(sampleIndex: 13, min: 0.9, max: 2) + randomScalar(sampleIndex: 14, max: 6.283)
output Sway = vector3(sin(aside), 0, sin(front) * 0.7) * Amount
```

Each Random node gives a particle the same number all its life, so every particle has its own pace and its own start. **Amount** is the largest speed in metres a second.

**The wind** is one Code node in the **Effect Graph**, outside the particles:

```text
now = time()
output Wind = vector3(0.42 + 0.28 * sin(now * 0.8), 0, 0)
```

1. In **Update**, add a **Particle Input Vector3** with the name `Wind`. The **Particle** card gets a pin with this name.
2. Wire the wind into that pin of every Particle card that it blows through. Now you change the wind in one place.
3. In **Update**, add **Velocity** + **Sway** + `Wind` and wire the sum into the **Velocity** of **Integrate Motion**. Do not write the sum back to the particle's Velocity: then the wind would be added again in each step.

The sample `WeatherSnow` is made like this. For a wind that swirls, or that is different from place to place, use a [Field](field.md) or the **Noise Force** module.

### The same particles in several layers {#layers}

Rain, snow and dust look deep when a few large particles are near and many small ones are far away. That does not need three Particle cards. Let each particle choose its layer when it is born. This Code node in **Spawn** holds the layers as a table:

```text
Place : input Vector3 = (0, 0, 0)
at    = breakVector3(Place)
pick  = randomScalar(sampleIndex: 21)
near  = pick < 0.04
mid   = pick < 0.32
//      near          middle       far
wide  = near ? 6    : mid ? 14   : 40
deep  = near ? -6   : mid ? 0    : 12
big   = near ? 0.16 : mid ? 0.09 : 0.06
clear = near ? 0.9  : mid ? 0.8  : 0.4
output Position = vector3(at.x * wide, at.y * 7, at.z * 5 + deep)
output Size     = vector2(big, big)
output Color    = vector4ToColor(vector4(0.9, 0.95, 1, clear))
```

1. Wire a random place from −0.5 to 0.5 into **Place**: a **Random Vector3**.
2. Wire **Position** into the particle, and **Size** and **Color** into **Initialize Particle**.
3. Set the **Rate** of the Emission to the sum of all layers. The numbers behind **pick** are their shares: here 4 % are near, 28 % in the middle and 68 % far.

For one more value of a layer, such as its speed, add a line. All layers have one card, one material and one Update, so you change them together.

**When the layers need different materials or Updates,** right-click the Effect Graph, choose **New Graph** and make the **Particle** card inside that group. Give the group pins for what differs, and [save it to the library](groups.md#reuse-it-in-other-effects). Place it once for each layer. When you change the group in the library, **Update all without conflicts** brings the change to all of them.

## Standard modules: the usual module stack

Most layers need the same few steps. They are standard modules (locked Graph Groups of ordinary nodes, see [Groups](groups.md)): insert one from the node list, wire the particle values (Position, Velocity, Life, Delta) and set its **settings** in the Inspector (they are Group instance values, so no constant nodes are needed). Curves such as **Alpha Curve** are edited the same way.

| Stage | Module | What it does |
| --- | --- | --- |
| Spawn | **Initialize Particle** | Random Life (Min–Max), Size × (1 ± Size Random), Color, random Rotation (degrees in, radians out) and Inverse Mass, ready for Particle Stage Output |
| Spawn | **Add Velocity** | A random direction inside a cone around Direction (Cone Angle in degrees) with a random speed (Speed Min–Max) |
| Spawn | **Add Velocity from Point** | Away from Point with a random speed (a negative speed points toward it) |
| Spawn | **Inherit Velocity** | Adds the emitter's velocity × Amount (from the Delta Matrix over Delta Time) |
| Update | **Size over Life** | Size × the same variation as Initialize Particle × Lerp(Start Scale, End Scale) × Scale Curve, recomputed each step |
| Update | **Color over Life** | Start Color → End Color, through up to 14 **Color Keys** between them ([Color Ramp](scalar-math-nodes.md#color-ramp)), alpha with Fade In / Fade Out (fractions of life) and an Alpha Curve |
| Update | **Alpha over Life** | Keeps the RGB, alpha = Opacity × fade × Alpha Curve |
| Update | **Velocity over Life** | Moves Position by an extra velocity (Start → End) that is not kept in Velocity |
| Update | **Rotation over Life** / **Rotation Rate** | Rotation from Start to End (degrees), or turning at Rate ± Rate Random degrees per second |
| Update | **Size by Speed** / **Color by Speed** | Size scale or colour from Speed Min to Speed Max |
| Update | **Limit Velocity** | Keeps the speed at or below Max Speed (Dampen 1 clamps at once) |
| Update | **Point Attraction Force** | Pulls toward Point by Strength (m/s²), fading to zero at Radius when Radius is above 0 |
| Update | **Kill in Sphere** / **Kill in Box** | Sets Life to 0 inside the volume (outside with Invert 1), so the particle is removed |
| Update | **End in Water** | Sets Life to 0 when the particle is in the water of a Fluid 3D: wire the **Density** of a World Field that reads the water; see [Spray of water](point-sets.md#spray-of-water) |
| Update | **Stay on Water** | Lets a particle float: it goes with the water of a Fluid 3D, and up or down to its surface; wire the **Velocity** and the **Density** of a World Field that reads the water; see [Foam of water](point-sets.md#foam-of-water) |
| Emission | **Spawn per Unit Distance** | Per Metre particles for each metre the emitter moves (at most Max Rate per second); add its Emitted Total into Spawn requests |
| Render Graph | **Camera Offset** | Moves the drawn Position toward the camera; see [Render Graph](render-graph.md) |
| Update | **Keep Height** | Takes the vertical part out of the velocity, for smoke that stays low; put it after the forces |
| Render Graph | **Fade by Distance** | Fades and shrinks by the distance from a point: whole at Full At, gone at Gone At |
| Render Graph | **Twinkle** | The alpha goes down and up, each particle at its own moment |
| Render Graph | **Flat on Ground**, **Stretch by Speed**, **Model Look At** | Which way a sprite or a model faces; see [Which way it faces](render-graph.md#which-way-it-faces) |
| Any | **One by One** | An Amount from 0 to 1 that starts later for each Number; see [One after the other](one-by-one.md) |

Modules that read the particle's Seed, Age or Life (Initialize Particle, Add Velocity, the over-life modules) work in Spawn or Update on both CPU and GPU. Their random values use Sample Indices from 1000 up, so they never repeat a Random node of your own. For streaks that grow longer when fast, use the sprite Render Graph preset **Stretch by Speed**. The `Reference*` samples are built from these modules: a layer is about 15 nodes. See [Particles on the GPU](gpu-particles.md#gpu-standard-modules).

## Emit from a procedural mesh (Point Sets)

Particles can start on the surface of a **Procedural Model**, so you can build the emitter shape inside the editor without importing an engine mesh. The model becomes a **Point Set**: its points and the values each point carries (position, normal, UV, color). The Effect Graph uses a Point Set by its name.

1. On the document's first screen, open **Attribute Graph → Edit Graph**.
2. Add **Procedural Model** and **Point Set Output**. Choose the model's shape, for example Sphere, and connect it to **Point Set Output → Source**. Give the Point Set a name, for example `Sphere`.
3. Go back and open the **Effect Graph**, then **Particle → Spawn**.
4. Add **Point Set Sample** and choose `Sphere` in its **Point Set** setting. It picks a place on the surface for each particle and outputs it as a **Location**.
5. Connect the Location to **Read Point Attributes**. Connect **Position** to the particle position, and multiply **Normal** by a speed for the velocity.
6. Play the effect. New particles appear on the shape and move outward.

The `CpuMeshSurface` sample shows these connections.

* **Pick:** Surface picks a triangle by its area and a uniform point on it. Vertex picks a vertex. **Index** (0 or more) picks that triangle or vertex instead of a random one. **Point Set Info** gives the number of points and triangles.
* **UV0 and Color** are read at the same place. Color is the mesh's vertex color, not a texture.
* **Space:** positions and normals are in the model's own space. Move them with **Emitter Input → Matrix** (the sample uses Transform Point).
* **Read again later:** connect the Location to **Particle Stage Output → Location** in Spawn (under the advanced pins). In Update, **Particle Stage Input → Location** gives it back, so a particle can follow the same surface point while the model changes.
* **Same place without storing:** the same **Random stream** gives a particle the same place in Spawn and Update.

If the model changes over time, Read Point Attributes returns the current shape at the stored place. GPU particles read Point Sets the same way. **Engine Mesh** and **Skeletal Mesh** use the engine's meshes; the five-minute [Point Sets tutorial](point-sets.md) covers them and the Field and Topology routes.

## Send values in and out

Inside Spawn or Update, add named **Particle Input** and **Particle Output** nodes. Each becomes a pin on the **Particle** card. The first wire gives it a [type](groups.md#input-type), or you choose it: Scalar, Bool, Vector 3, Vector 4 or Signal.

* An input in **Spawn** is read when each particle is born. An input in **Update** is read on every step. When **Runs on** is **GPU**, up to 22 numbers can come from the Effect Graph ([Particles on the GPU](gpu-particles.md)).
* **Particle Input Signal**, **Particle Output Signal**, and **Particle Output** run on the CPU only. Each Signal from the parent graph reaches every particle on the next step.
* A **Particle Output** sends a value per particle. If many particles write one output, the value from the newest particle is kept.

The game can hear each particle too: wire a **Particle Output Signal** to an Output Signal of the graph (CPU only). See [Signals from particles](game-io.md#particle-signals).

## React to nearby particles

Place **Nearby Particles** in Spawn or Update to make a particle respond to other live particles of the same **Particle** card, for example to push a dust puff away from its crowd or fade sparks that cluster. Set **Radius** and use the outputs:

* **Count** and **Found**: how many other particles are closer than Radius.
* **Nearest ID** and **Nearest Distance**: the closest particle. Connect Nearest ID to **Read Particle By ID** to read its values. With no neighbour, Nearest ID is 0 and Nearest Distance equals Radius.
* **Center**: the average neighbour position. Subtract it from Position for a simple direction away from the crowd.
* **Complete**: false when **Search Limit** (default 256) was reached; raise the limit or reduce Radius.

All particles read the positions from the start of the step, so the order of particles does not change the result. Runs on CPU only (not available when **Runs on** is **GPU**).

## React to other particles and effects (World Field)

Let sparks glow while they drift near a stream, let a blast throw them, or let dust follow a ribbon of another effect. Put a **World Field** node into Spawn or Update and choose a Field; it tells each particle how strongly it is pushed and how near it is. On both CPU and GPU, wire its **Position** pin when you want to read the field at another place than the particle's current position. [Field](field.md) shows what you can make, and [Sparks that glow near a stream](fields.md#glow-near-a-stream) is a first example.

Other effects see this particle's particles only when **Write to World Field** is on in the **Particle** card's Inspector (off by default). It then publishes them, with the effect's and its own tags, to the World Field graphs that collect Libera particles.

<a id="collide-with-planes-spheres-and-boxes"></a>
## Collide with planes, spheres and boxes

Place **Collide Plane**, **Collide Sphere**, **Collide Box**, **Collide Shape** or **Collide Field** in Update to bounce particles: a ground, a wall, a ball, a crate, or a Field. Wire the particle's position **after it moved** (for example the Position of **Integrate Motion**) and its Velocity, then wire the node's **Position** and **Velocity** outputs to Particle Stage Output. Chain several nodes for several shapes. Try the `CpuCollideSparks` and `CpuCollideRain` samples.

* **Collide Field** runs on both CPU and GPU: choose an **SDF Field** or a **Scene Depth** field by name, and wire Position, Velocity, Radius (or **Radius from Size** with **Size Factor**), Bounce and Friction to get Position, Velocity and Hit.

* **Radius**: the particle's radius in metres; the particle stops that far from the surface.
* **Radius from Size** (off at first): the radius follows the particle's **Size** instead, so a sprite touches the surface with its edge at every size, also while it grows or shrinks. **Size Factor** takes the place of Radius: the radius is half the smaller side of Size × Size Factor. See [below](#radius-from-the-size).
* **Bounce** (0 to 1): how much of the speed into the surface comes back. 0 stops it there, 1 bounces without loss.
* **Friction** (0 to 1): how much of the sliding speed is lost on each contact. Bounce 0 with Friction 1 stops the particle where it lands.
* **Plane**: **Point** and **Normal**; the side the normal points to is free. **Sphere** and **Box**: **Center** and **Sphere Radius** or **Half Size** (axis-aligned, in the particle's space). **Inside** 1 keeps particles inside the sphere or box instead (a room or a jar).
* **Hit** is 1 in a step where the particle touches the shape, else 0:
  * kill on hit: multiply Life by 1 − Hit, or put a second **Particle Stage Output** with only **Life** wired after a **Compare** (pins without a wire change nothing);
  * count hits: add Hit to a custom attribute (**Particle Custom Attribute** → Add → **Set Particle Custom Attribute**);
  * spawn from hits: **Compare** (Hit > 0.5) → **Emit Event**, then read the hits with [Event Points](point-sets.md#event-points), as `CpuCollideRain` does for its splashes.

Collision is tested once per step at the moved position. A shape thinner than the distance a particle travels in one step (speed ÷ frame rate) can be passed through; make floors and roofs thicker than that. A particle whose centre got inside a solid box leaves through the nearest face. **Collide Shape** gives the same results on both CPU and GPU; see [Particles on the GPU](gpu-particles.md#bounce-off-planes-spheres-and-boxes).

<a id="radius-from-the-size"></a>
### Radius from the size

With **Radius from Size** on, Collide Plane, Sphere, Box, Shape, Field and Scene Depth take the radius from the particle:

`radius = min(Size X, Size Y) ÷ 2 × Size Factor`

* Size is the full width and height of a sprite in metres, so half of it reaches from the centre to the edge. With two different sides the smaller one counts, so a flat or long sprite lies on the ground instead of floating above it; its long side can dip into the surface when it stands upright. To count the longer side, raise Size Factor.
* It is the Size this stage gives the particle in the same step, so a growing particle rests on the surface without sinking in, and its speed does not change by being lifted. When only some particles get a Size there, or the Size depends on the collision's own Hit, the Size before the step counts.
* A Size of 0 is a point: its centre touches the surface.
* While the option is on, a wire to **Radius** is not read.
* The renderer's Draw scale, the Draw Matrix and changes of the size in a Render Graph are not included; use Size Factor for them. A Model card draws its mesh at the mesh's own size, whatever the particle's Size: leave the option off there and set **Radius** to half the width. Only when its Render Graph wires the Size into **Scale** does the mesh grow with the Size; then set Size Factor to the width of the mesh in metres.
* It adds two small calculations for all Collide nodes of a stage and one for each node. A node with the option off costs what it did.

<a id="collide-with-the-scene-depth"></a>
### Collide with what the camera sees

**Collide Scene Depth** bounces particles off the level itself: floors, walls and props the camera sees, with no shapes to place. Wire it like Collide Plane (Position after it moved, Velocity; Radius, Bounce, Friction; the same Hit output). **Thickness** (m) is how far behind a surface still counts as touching it. A particle that moves further than that in one step still hits, if it was in front of the surface one step before. Try the `CpuCollideSparks` sample: this node is the last of its three, so its sparks bounce off its own ground and crate and also off whatever stands in your level.

* The engine hands the depth on its own in Unreal, Unity and Godot as soon as an effect uses the node: a small copy of the main camera's depth (at most 256 texels a side), one or two frames late. In Unity it is the [effect's camera](render-graph.md#engine-support), with or without the `MainCamera` tag; effects with different cameras share the depth of one of them. In other engines, pass it through the C ABI (`libera_effect_world_set_scene_depth`); see [Engine integration](engine-integration.md).
* Only what is on screen collides; outside the view, or before the first depth arrives, nothing is hit (Hit 0).
* The depth belongs to the engine world: every effect in it reads the same image. On the GPU, particles read the full-resolution depth with **Collide Field** and the Scene Depth field ([Particles on the GPU](gpu-particles.md)); the two give the same response.

<a id="custom-attributes"></a>
## Give particles values of your own

Select the **Particle** card, or an Particle Stage Input or Output in one of its stages, and press **+ Add Custom Attribute** in the Inspector. Each attribute has a name and a type: Scalar, Vector 2, 3 or 4, Color or Bool. Every particle keeps its own value.

* **Write** it with its pin on **Particle Stage Output** (in every step), or with **Set Particle Custom Attribute** when a Signal comes.
* **Read** it from its pin on **Particle Stage Input** or **Read Particle By ID**, or with **Particle Custom Attribute**.
* **Draw** with it: **Render Particle Custom** in a [Render Graph](render-graph.md), or **Particle values → Material**. On a Sprite or Model card, a material parameter without a link takes the attribute with the same name and number of values.

An attribute is 0 until something writes it, and takes 4 bytes per particle for each number. A new name or type goes to every card that uses it. For a value that only Update needs, use a **Variable** instead; a right click on its card, or on an attribute's card in Update, converts one into the other.

## Send particles to a goal

Scattered particles can gather into letters, a logo or a ball. They can also break up and return to where they were.

Give each particle a place to go to (**Target**), the colour it has there (**Target Color**) and its own place (**Home**). **Spring** pulls it there like a spring, with some swing; **Arrive** lets it land at the time you set.

More: [Goals](particle-goals.md)

## Constraints

Make a rope that swings, a cloth that falls over a ball, or a chain that breaks, all from particles. The particles keep their distance, so when you pull one, its neighbours follow.

1. In the stage **Connect**, press **+ Add ▸ Topology** and join the particles with lines. One row becomes a rope; rows and columns become a cloth.
2. Press **+ Add ▸ Constraint** below it. It takes those lines and corrects the particles along them.
3. Set **InvMass** to 0 for the particles that you want to pin. They stay where they are, and the others hang from them.
4. For a floor or a ball to fall on, put a **Constraint Shape** above the Constraint Solver.

Raise **Compliance** and the rope gives like rubber; lower it and it is as firm as a chain. With more **Damping** it stops swinging sooner.

[Constraint](constraint.md) shows what the settings do to the picture. [Constraint Solver](constraints.md) shows how to build it step by step.

## Draw particles as a ribbon

1. In the particle's stage **Connect**, press **+ Add ▸ Topology** and choose **Edit Graph** on the card. Join the particles into a Trail, Chain or Radial and name it with a **Topology Output**, for example `Wake`. See [Topology](particle-topology.md).
2. Back in the Flow, choose **+ Add Renderer → Ribbon Renderer**. The new card says no topology is selected yet.
3. Select the Ribbon card and pick **◆ Wake** under **Topology** in the Inspector. Set its width and tint there.
4. For a textured ribbon, wire a material to the **Particle** card's *Ribbon Renderer: Material* pin: a Procedural Material with a Procedural Texture inside, or an Engine Material. With none, the ribbon is white, coloured by the particles ([Ribbon renderer](ribbon-renderer.md#material)).

[![Ribbon renderer drawing ◆ Wake, with the topology picked in the Inspector](images/editor/ribbon-renderer-en.png)](images/editor/ribbon-renderer-en.png)

You can add the renderer before you build the topology. It draws nothing until you pick one. The same Ribbon card works on both CPU and GPU. To draw a line that is not made of particles, such as a rope with fixed ends, see [Ribbon](ribbon-renderer.md).

<a id="spawnable-ownership"></a>

## Particles inside Spawnables

**Particle** cards work inside Spawnable Groups, including nested ones, on both CPU and GPU. Each spawned instance has its own particles, and an input marked Capture or Live reads that instance's parent. When a Spawnable's life time ends, it stops emitting, and its remaining particles finish their lives before it is removed. Stopping a parent clears its own children only.

## Animate a texture sheet

Apply an animation made in the Sprite editor to a **Sprite Renderer**. It supports any cell layout, frame order, per-frame durations, playback range, looping and layered parts.

1. In the particle's Flow, select the **Sprite Renderer** card.
2. Open **Window → Sprite Animation**, select the texture, and edit its cells and timeline. For an evenly spaced sheet, enter the cell size in **Grid (px)** and choose **Fill track from grid**.
3. Select the **Particle** card and click **Apply to selected node** in the Sprite editor. The animation is stored on the renderer. The texture goes into the renderer's material: the first texture of a wired Engine Material, the **Engine Texture** of a wired Procedural Material, or a new Procedural Material with an Engine Texture when nothing is wired.
4. Play the effect. Each new particle starts its own animation; pausing or slowing the effect also pauses or slows it. A clip that does not loop holds its last frame.
5. To edit it again, select the renderer and choose **Load selected node settings**.

See [Sprite Animation](sprite-animation.md) for the full steps. The material that the Sprite editor makes plays the animation by itself. Your own material plays it when it uses the **Sprite Flipbook** operation in a Procedural Material (or reads the flipbook values in an engine shader; see [Engine materials](engine-integration.md#engine-materials)); a material that does not read them shows its whole texture. Turn on **Frame blending** to crossfade frames in slow motion.

<a id="sort-particles"></a>

## Draw smoke back to front

Alpha-blended smoke, clouds and dust look wrong when a near puff is drawn before a far one. Select a **Sprite Renderer** or **Model Renderer** card (or its Direct card) and set **Sort particles**:

| Choice | Draws first |
| --- | --- |
| **No (simulation order)** | The order the simulation keeps its particles (the default, and the cheapest). |
| **View depth (back to front)** | The particles farthest along the camera's view direction. Use this for most smoke. |
| **Distance from camera (far to near)** | The particles farthest from the camera position. Use it when the camera is inside the effect. |
| **Oldest first** | The oldest particles, so the newest are on top. |
| **Youngest first** | The newest particles, so the oldest are on top. |

The sort uses the position the renderer's [Render Graph](render-graph.md) draws (an offset or a Camera Wrap included)
and the camera of the scope's Render View. Particles at the same depth keep a fixed order, so every engine draws the
same image, and a GPU renderer draws the same order as a CPU one. In a CPU sprite composition each part is drawn for
all particles in this order, then the next part; a GPU sprite draws each particle's parts together.

<a id="sort-method"></a>

**Sort method.** With **View depth** or **Distance** you can trade some accuracy for speed:

| Choice | What it does | Wrong order only when |
| --- | --- | --- |
| **Exact (every particle)** | Every particle in order (the default). | Never. |
| **Cells (by cell centre, faster)** | Cuts the particles' box into **Cells per axis** × the same × the same cells (2–8; 2, 4, 8 are an octree 1, 2, 3 levels deep) and draws the cells back to front by their centre. Particles inside one cell keep the simulation order. | Two particles are closer in depth (or distance) than about one cell. |
| **Buckets (by distance range, fastest)** | Cuts the depth (or distance) range into **Buckets** (16–512) and draws the buckets back to front. Particles inside one bucket keep the simulation order. | Two particles are closer in depth (or distance) than one bucket. |

The box is the particles' own box when **Runs on** is **CPU** (measured every frame) and the renderer's **Fixed** bounds when **Runs on** is **GPU** ([Bounds](draw-order.md#bounds)); particles outside it go to the nearest edge cell or bucket. A GPU renderer without a Fixed box sorts exactly. The order is still fixed for the same frame, so every engine draws the same image, and GPU and CPU draw the same order. Choose Cells or Buckets for large, soft smoke where a slightly wrong order between neighbours is invisible, and keep Exact for a few large, sharp particles. Oldest and Youngest first are always exact.

Sorting costs time every frame: about 0.6 ms for 10,000 particles and 7 ms for 100,000 with Exact, and about 6 to 15
times less with Cells or Buckets (see [Limits and costs](limits-and-costs.md#sorting-cost)). Additive sprites look the
same in any order, so leave them at **No**. The order between renderers and between effects is set in the [Draw Stack](draw-order.md).

**What sorting cannot fix.** The sort orders whole particles by one point each (the position the renderer draws), so
it cannot order the triangles inside one particle or between particles that cut through each other. Two cases come up
often:

* **Crossed quads**: a model made of two or three quads crossing at the same center (a cheap "3D" puff or plant). All its
  quads share one depth, so half of each quad is always drawn in the wrong order, from every angle.
* **Particles that intersect**: large overlapping quads or models whose centers are close. Whichever is drawn first,
  part of it is in front of the other.

No sort mode helps here. Instead use a material with **Additive** blending (order does not matter), alpha test / cutout with depth
writing (no blending), camera-facing sprites instead of crossed quads, or soft particles to hide the cut lines.

<a id="speed"></a>
## Keep CPU particles fast

When **Runs on** is **CPU**, each step of a **Particle** card runs its Spawn and Update graphs in one of two ways:

* **Batch path**: blocks of 32 particles at a time. This is the normal way and many times faster.
* **Interpreter**: one particle at a time, for graphs the batch path cannot run yet: Loop Clock, Signal Capture, a Previous Value whose Reset the particle's own Signals reach, and custom nodes with state. A step in which an Input Signal arrives in the stage also runs this way, that step only. Reads of nearby particles, World Fields, scene depth and Spawn Index, Compare, Signal AND, Signal OR, Signal to Number, Quality Branch and Sequence with the Signals they send, Emit Event, the Constraint Solver, Current Phase, Phase Time, Enum Select, Branch Time, Previous Value and Game I/O outputs run on the batch path.

The two give the same results bit for bit. When a stage runs one particle at a time, the **Particle** card says so in its last line, and so does the node that is the cause; the Inspector gives the reason. The editor finds this out after each edit. For the numbers, measure the effect in the editor ([Measure in the editor](limits-and-costs.md#measure-in-the-editor)) or ask an AI client to run `libera_statistics`. There is no list of slow nodes to learn and no special way to build a graph: apart from the few cases above, every graph gets the same speed-ups, and the cost follows from how much it calculates and for how many particles. When the measurement names a node, look at that node; otherwise build the graph as it is easiest to read.

A system with many particles (about 2,000 and more) splits its Update over several threads, up to 8 by default. The result is the same for any number of threads, so an effect looks the same on every machine. The threads are the game's: Unreal tasks (`libera.Threads.Lanes`), Godot's WorkerThreadPool (Project Settings > Libera Fx > Threads > Lanes) and Unity's `LiberaFxWorkerThreads.WorkerCount`. LIBERA FX starts no threads of its own. A custom engine hands its threads over as described in [Threads](custom-engine.md#threads).

## Limits

* **Particle** cards work at the root, in Graph Groups and in Spawnable Groups. A particle stage cannot contain another particle, a Draw node or lifetime nodes such as Delay or Life Time.
* Signals from the parent graph reach all particles; they cannot target one particle.
* **Particle capacity** and the queue sizes are fixed. Particles and messages beyond them are dropped and [counted](limits-and-costs.md#what-is-counted), the engine logs one warning, and the effect goes on. Raise the capacity if the count is not 0.
* Memory follows the particles that are alive, not the capacity: a playing effect takes more as it emits more, in steps of 64 particles, up to its capacity. It keeps that memory until it stops, so a steady effect allocates nothing. A [prepared playback](engine-integration.md#prepared-playback) holds the full capacity from the start instead.
* An effect cannot be played backwards. To go back in time, restart it.
* Use an editor and engine SDK from the same release.

## Next steps

- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
